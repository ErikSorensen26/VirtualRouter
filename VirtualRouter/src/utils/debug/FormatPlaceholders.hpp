/**
 * @file FormatPlaceholders.hpp
 * @brief Stand-in values for the names a show format reads, so it can render before its prop tree has them.
 * @ingroup UTILS_DEBUG
 *
 * @defgroup UTILS_DEBUG Debug Utilities
 * @ingroup UTILS
 * @brief Helpers for developing and inspecting the router.
 */

#ifndef FORMAT_PLACEHOLDERS
#define FORMAT_PLACEHOLDERS

#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "command/show/nodes/FormatNode.hpp"
#include "registry/show/data/Context.hpp"
#include "utils/TokenHash.hpp"

/**
 * @brief A value for every name a format's ${...} expressions use, so a format renders before its prop tree has the props.
 * @ingroup UTILS_DEBUG
 *
 * Doubles as a prop tree for ShowContext::of. A name used inside an iteration becomes a list of ITEMS entries per
 * level of nesting, each text numbered by where it sits, such as `<name 2 1>`.
 */
class FormatPlaceholders
{
public:
    /// @brief How many items a placeholder list holds.
    static constexpr size_t ITEMS = 3;

    /// @brief Scans the format under @p root for the names its expressions use and invents a value for each.
    explicit FormatPlaceholders(show::Node root)
    {
        std::vector<uint32_t> lists;
        visit(root, lists);
        for (auto& [tok, name] : names) build(tok, name);
    }

    FormatPlaceholders(const FormatPlaceholders&) = delete;
    FormatPlaceholders& operator=(const FormatPlaceholders&) = delete;

    /// @brief A context over the placeholders; it points into this object, which must outlive it.
    show::ShowContext context() { return show::ShowContext::of<FormatPlaceholders>(*this); }

    size_t count() const { return names.size(); }

    /// @brief The names @p real cannot resolve, which are the ones a render with it as the primary context takes from here.
    std::vector<std::string> missingFrom(const show::ShowContext& real) const
    {
        std::vector<std::string> out;
        for (const auto& [tok, name] : names)
        {
            show::Value ignored;
            if (!real.lookup(tok, ignored)) out.push_back(name.text);
        }
        return out;
    }

    /// @brief ShowContext::of's tree interface: this object is its own root.
    using Root = FormatPlaceholders;

    template <typename F>
    static bool visitProp(uint32_t tok, Root& root, F&& visitor)
    {
        auto it = root.values.find(tok);
        if (it == root.values.end()) return false;
        // The visitor moves from what it is given, and the placeholder must survive every lookup.
        visitor(show::Value(it->second));
        return true;
    }

    static void scopeOf(uint32_t tok, Root& root, std::vector<uint32_t>& out)
    {
        auto it = root.names.find(tok);
        if (it != root.names.end()) out = it->second.lists;
    }

private:
    /// @brief What the format uses a name for, which fixes the shape of its placeholder.
    struct Name
    {
        std::string text;
        std::vector<uint32_t> lists; ///< The iterations around its first use, outermost first.
        bool isList = false;         ///< Iterated by an in="${name}".
    };

    void visit(show::Node n, std::vector<uint32_t>& lists)
    {
        // An in= is evaluated before its iteration starts, so it belongs to the lists around it.
        uint32_t scope = 0;
        for (const show::Attribute& a : n.attributes())
        {
            if (a.form != show::Form::EXPR) continue;
            const std::string_view body = n.str(a.value);
            collect(body, lists);

            if (a.is(show::Attr::IN))
            {
                const std::string_view trimmed = trim(body);
                scope = utils::tokenHash(trimmed);
                if (isIdentifier(trimmed)) names[scope].isList = true;
            }
        }

        // <raw> and <sep> print their text as it is; everything else interpolates it.
        if (n.type() != show::Element::Type::RAW && n.type() != show::Element::Type::SEP)
            interpolated(n.text(), lists);

        if (scope) lists.push_back(scope);
        for (show::Node c : n) visit(c, lists);
        if (scope) lists.pop_back();
    }

    void interpolated(std::string_view text, const std::vector<uint32_t>& lists)
    {
        for (size_t open = text.find("${"); open != std::string_view::npos; open = text.find("${", open + 2))
        {
            const size_t close = text.find('}', open + 2);
            if (close == std::string_view::npos) return;
            collect(text.substr(open + 2, close - open - 2), lists);
        }
    }

    // Records every name in one expression body; quoted text, numbers, members after '.' and the builtins are not names.
    void collect(std::string_view body, const std::vector<uint32_t>& lists)
    {
        size_t i = 0;
        while (i < body.size())
        {
            const char c = body[i];
            if (c == '\'' || c == '"')
            {
                const size_t close = body.find(c, i + 1);
                i = close == std::string_view::npos ? body.size() : close + 1;
                continue;
            }
            if (!startsName(c) && !std::isdigit(static_cast<unsigned char>(c)))
            {
                ++i;
                continue;
            }

            const size_t start = i;
            while (i < body.size() && (std::isalnum(static_cast<unsigned char>(body[i])) || body[i] == '_')) ++i;
            const std::string_view word = body.substr(start, i - start);

            const bool member = start > 0 && body[start - 1] == '.';
            if (!startsName(word.front()) || member || word == "true" || word == "false" || word == "ITEM") continue;

            Name& name = names[utils::tokenHash(word)];
            if (name.text.empty())
            {
                name.text = std::string(word);
                name.lists = lists;
            }
        }
    }

    // One level of list per iteration around the name; the leaf is the name itself, numbered by where it sits.
    void build(uint32_t tok, const Name& name)
    {
        std::vector<size_t> at;
        values[tok] = level(name, 0, at);
    }

    show::Value level(const Name& name, size_t depth, std::vector<size_t>& at) const
    {
        show::Value v;
        if (depth == name.lists.size() && !name.isList)
        {
            v.text = label(name.text, at);
            return v;
        }

        v.isList = true;
        for (size_t i = 0; i < ITEMS; ++i)
        {
            at.push_back(i + 1);
            if (depth == name.lists.size()) v.items.push_back(leaf(label(name.text, at)));
            else v.items.push_back(level(name, depth + 1, at));
            at.pop_back();
        }
        return v;
    }

    static show::Value leaf(std::string text)
    {
        show::Value v;
        v.text = std::move(text);
        return v;
    }

    static std::string label(const std::string& name, const std::vector<size_t>& at)
    {
        std::string out = "<" + name;
        for (size_t i : at) out += " " + std::to_string(i);
        return out + ">";
    }

    static bool startsName(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }

    static bool isIdentifier(std::string_view s)
    {
        if (s.empty() || !startsName(s.front())) return false;
        for (char c : s)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return false;
        return true;
    }

    static std::string_view trim(std::string_view s)
    {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        return s;
    }

    std::unordered_map<uint32_t, Name> names;
    std::unordered_map<uint32_t, show::Value> values;
};

/**
 * @brief What a format renders against while its props are being written.
 * @ingroup UTILS_DEBUG
 *
 * context() answers with placeholders only; the real values are consulted just to count the names they lack (see the
 * TODO on the constructor). The placeholders are owned here, so the scope cannot be copied or moved.
 */
class PlaceholderScope
{
public:
    /**
     * @brief Builds the placeholders for one format and counts the names @p real lacks.
     *
     * @param root The format being rendered.
     * @param real The format's own values, if it has any yet.
     */
    // TODO: originally held a second ShowContext (`scope`) falling back to `invented`, built from `real ?
    // *real : invented`; that needs ShowContext copy-constructible, which it no longer is. Commented out
    // to unblock the build, not fixed -- context() now always returns the placeholders, so `real`'s own
    // values are not read.
    PlaceholderScope(show::Node root, const std::optional<show::ShowContext>& real)
        : placeholders(root),
          invented(placeholders.context()),
          placeheld(real ? placeholders.missingFrom(*real).size() : placeholders.count())
    {
    }

    PlaceholderScope(const PlaceholderScope&) = delete;
    PlaceholderScope& operator=(const PlaceholderScope&) = delete;

    show::ShowContext& context() { return invented; }

    /// @brief How many names the real values lacked.
    size_t count() const { return placeheld; }

private:
    FormatPlaceholders placeholders;
    show::ShowContext invented;
    size_t placeheld;
};

#endif // FORMAT_PLACEHOLDERS
