// ShowCompiler.cpp

#include "ShowCompiler.h"
#include "utils/text/TextCursor.hpp"
#include "ShowDefines.h"
#include "nodes/CmdCondition.h"
#include "nodes/ElementSchema.hpp"
#include "utils/TokenHash.hpp"
#include "utils/text/Xml.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace show::compiler
{
namespace
{
constexpr std::string_view ROOT_TAG = "show";
constexpr std::string_view ENTRY_TAG = "e";

bool isExpr(std::string_view v)
{
    return v.size() > 3 && v.starts_with("${") && v.back() == '}';
}

std::string_view exprBody(std::string_view v)
{
    return v.substr(2, v.size() - 3);
}

// [a-z0-9]+(-[a-z0-9]+)*
bool isJsonKey(std::string_view v)
{
    if (v.empty() || v.front() == '-' || v.back() == '-') return false;
    char prev = 0;
    for (char c : v)
    {
        if (c == '-' && prev == '-') return false;
        if (c != '-' && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9')) return false;
        prev = c;
    }
    return true;
}

std::optional<uint32_t> parseUint(std::string_view v)
{
    uint32_t out = 0;
    auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), out);
    if (v.empty() || ec != std::errc{} || ptr != v.data() + v.size()) return std::nullopt;
    return out;
}

std::vector<std::string_view> splitSpaces(std::string_view v)
{
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < v.size())
    {
        while (i < v.size() && v[i] == ' ') ++i;
        size_t j = i;
        while (j < v.size() && v[j] != ' ') ++j;
        if (j > i) out.push_back(v.substr(i, j - i));
        i = j;
    }
    return out;
}

// A line break and the indentation after it are layout; everything else, a space before the break included, is content.
std::string normalizeText(std::string_view v)
{
    std::string out;
    out.reserve(v.size());
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (v[i] != '\n')
        {
            out.push_back(v[i]);
            continue;
        }
        if (!out.empty() && out.back() == '\r') out.pop_back();
        while (i + 1 < v.size() && (v[i + 1] == ' ' || v[i + 1] == '\t')) ++i;
    }
    return out;
}

// What an attribute of each kind must look like, for the error when it does not.
const char* expected(Kind kind)
{
    switch (kind)
    {
        case Kind::BOOL:           return "true or false";
        case Kind::COUNT:          return "a non-negative integer";
        case Kind::POSITIVE:       return "a positive integer";
        case Kind::CHAR:           return "a single character";
        case Kind::TEXT:           return "text";
        case Kind::JSON_KEY:       return "a JSON key (lowercase words joined by -)";
        case Kind::SHOW_LIST:      return "a space-separated list of show names";
        case Kind::CMD_PATH:       return "a space-separated list of command words";
        case Kind::CMD_EXPR:       return "a command condition of words, ^ $ ! && || and parentheses";
        case Kind::NCNAME:         return "a name";
        case Kind::EXPR:           return "an expression ${...}";
        case Kind::ALIGN:          return "left, right or center";
        case Kind::HEAD_ALIGN:     return "one of left/right/center and one of top/bottom";
        case Kind::ON_EMPTY:       return "keep or drop";
        case Kind::TABLE_SEP:      return "dash, plus or custom";
        case Kind::DURATION_STYLE: return "hms, short, uptime, long or sparse";
        case Kind::COLOR:          return "a colour name or ${...}";
        case Kind::BASE_COLOR:     return "one of the eight base colours or ${...}";
        case Kind::WIDTH:          return "a column count, $TERM, $TABLE or ${...}";
    }
    return "valid";
}

struct Encoded
{
    uint32_t value;
    Form form;
};

// Keeps the cmd path stack in step with the element being emitted: whatever way emit() returns, its own path is popped.
class CmdScope
{
public:
    explicit CmdScope(std::vector<std::string>& stack) : stack(stack) {}
    CmdScope(const CmdScope&) = delete;
    CmdScope& operator=(const CmdScope&) = delete;
    ~CmdScope() { if (pushed) stack.pop_back(); }

    void push(std::string path)
    {
        stack.push_back(std::move(path));
        pushed = true;
    }

private:
    std::vector<std::string>& stack;
    bool pushed = false;
};

// Emits every format into one Output, sharing identical element and attribute runs across all of them.
struct FormatEmitter
{
    command::CompileContext& ctx;
    Output& out;

    std::unordered_map<std::string, uint32_t> elementRuns; // Run bytes to their offset.
    std::unordered_map<std::string, uint32_t> attrRuns;


    std::string origin; // The file being compiled, for diagnostics.

    std::vector<std::string> cmdStack; // The cmd paths of the element being emitted and its ancestors.
    std::vector<std::string>* cmdPaths = nullptr; // Where the current format's full cmd paths go.

    FormatEmitter(command::CompileContext& ctx, Output& out) : ctx(ctx), out(out) {}

    [[noreturn]] void fail(const Source& at, const std::string& msg) const
    {
        throw std::runtime_error("show::compiler: '" + origin + "': <"
            + (at.isText() ? std::string("#text") : at.element) + ">: " + msg);
    }

    uint32_t intern(std::string_view s) { return ctx.strings.intern(s); }

    // Element and Attribute have no padding, so equal bytes are equal runs; children are placed before their parent.
    template <typename T>
    uint32_t place(std::vector<T>& section, std::unordered_map<std::string, uint32_t>& runs,
                   const std::vector<T>& run, const char* what)
    {
        if (run.empty()) return 0;

        std::string key(reinterpret_cast<const char*>(run.data()), run.size() * sizeof(T));
        auto it = runs.find(key);
        if (it != runs.end()) return it->second;

        if (section.size() + run.size() > UINT32_MAX)
            throw std::runtime_error(std::string("show::compiler: ") + what + " count exceeds uint32");

        const uint32_t off = static_cast<uint32_t>(section.size());
        section.insert(section.end(), run.begin(), run.end());
        runs.emplace(std::move(key), off);
        return off;
    }

    Element::Type resolveType(const Source& src, const Element::Type* parent) const
    {
        if (src.element == ENTRY_TAG)
        {
            if (parent && *parent == Element::Type::KV) return Element::Type::KV_E;
            if (parent && *parent == Element::Type::LEGEND) return Element::Type::LEGEND_E;
            fail(src, "<e> is only an entry of <kv> or <legend>");
        }

        const auto type = static_cast<Element::Type>(utils::tokenHash(src.element));
        const ElementSpec* spec = find(type);
        if (!spec || spec->name != src.element)
            fail(src, "unknown element");
        return type;
    }

    template <typename R>
    std::optional<Encoded> keyword(const R& domainValues, std::string_view v) const
    {
        const uint32_t tok = utils::tokenHash(v);
        if (!domain::contains(domainValues, tok)) return std::nullopt;
        return Encoded{ tok, Form::KEYWORD };
    }

    // One horizontal and one vertical at most, in either order; stored horizontal first so each pair has one hash.
    std::optional<Encoded> headAlign(std::string_view v) const
    {
        std::string_view horizontal, vertical;
        for (std::string_view t : splitSpaces(v))
        {
            const bool isVertical = t == "top" || t == "bottom";
            const bool isHorizontal = t == "left" || t == "right" || t == "center";
            if (isVertical && vertical.empty()) vertical = t;
            else if (isHorizontal && horizontal.empty()) horizontal = t;
            else return std::nullopt;
        }

        std::string canonical(horizontal);
        if (!vertical.empty()) canonical += (canonical.empty() ? "" : " ") + std::string(vertical);
        if (canonical.empty()) return std::nullopt;
        return keyword(domain::kHeadAlign, canonical);
    }

    std::optional<Encoded> encode(Kind kind, std::string_view v)
    {
        if (isExpr(v) && (kind == Kind::EXPR || kind == Kind::COLOR
                          || kind == Kind::BASE_COLOR || kind == Kind::WIDTH))
            return Encoded{ intern(exprBody(v)), Form::EXPR };

        switch (kind)
        {
            case Kind::BOOL:
                if (v == "true") return Encoded{ 1, Form::LITERAL };
                if (v == "false") return Encoded{ 0, Form::LITERAL };
                return std::nullopt;

            case Kind::COUNT:
                if (auto n = parseUint(v)) return Encoded{ *n, Form::LITERAL };
                return std::nullopt;

            case Kind::POSITIVE:
                if (auto n = parseUint(v); n && *n > 0) return Encoded{ *n, Form::LITERAL };
                return std::nullopt;

            case Kind::CHAR:
                if (v.size() != 1) return std::nullopt;
                return Encoded{ static_cast<unsigned char>(v.front()), Form::LITERAL };

            case Kind::TEXT:
                return Encoded{ intern(v), Form::LITERAL };

            case Kind::JSON_KEY:
                if (!isJsonKey(v)) return std::nullopt;
                return Encoded{ intern(v), Form::LITERAL };

            case Kind::NCNAME:
                if (!isNcName(v)) return std::nullopt;
                return Encoded{ intern(v), Form::LITERAL };

            case Kind::SHOW_LIST:
            case Kind::CMD_PATH:
            {
                const std::vector<std::string_view> names = splitSpaces(v);
                if (names.empty()) return std::nullopt;

                std::string joined;
                for (std::string_view s : names)
                {
                    if (!isNcName(s)) return std::nullopt;
                    joined += (joined.empty() ? "" : " ") + std::string(s);
                }
                return Encoded{ intern(joined), Form::LITERAL };
            }

            case Kind::CMD_EXPR:
            {
                try { cmdcond::validate(v); }
                catch (const std::runtime_error&) { return std::nullopt; }
                return Encoded{ intern(v), Form::LITERAL };
            }

            case Kind::EXPR:           return std::nullopt;
            case Kind::ALIGN:          return keyword(domain::kAlign, v);
            case Kind::ON_EMPTY:       return keyword(domain::kOnEmpty, v);
            case Kind::TABLE_SEP:      return keyword(domain::kTableSep, v);
            case Kind::DURATION_STYLE: return keyword(domain::kDurationStyle, v);
            case Kind::HEAD_ALIGN:     return headAlign(v);
            case Kind::COLOR:          return keyword(domain::kColor, v);

            case Kind::BASE_COLOR:     return keyword(domain::kBaseColor, v);

            case Kind::WIDTH:
                if (auto k = keyword(domain::kWidthKeyword, v)) return k;
                if (auto n = parseUint(v)) return Encoded{ *n, Form::LITERAL };
                return std::nullopt;
        }
        return std::nullopt;
    }

    // Sorted by key so equal sets share a run; an attribute left at its schema default is not stored.
    std::vector<Attribute> encodeAttributes(const Source& src, Element::Type type, const ElementSpec& spec)
    {
        std::vector<Attribute> attrs;
        std::vector<uint32_t> seen;

        for (const auto& [name, value] : src.attributes)
        {
            const uint32_t key = utils::tokenHash(name);
            seen.push_back(key);

            Attribute a{};
            a.key = key;

            // The name is checked as well as its hash, so a misspelling that hashes alike is still unknown.
            const std::optional<AttrRule> rule = attrRule(type, key);
            if (!rule || attrName(static_cast<Attr>(key)) != name)
                fail(src, "unknown attribute '" + name + "'");

            if (rule->defaultText && value == *rule->defaultText) continue;

            const std::optional<Encoded> enc = encode(rule->kind, value);
            if (!enc)
                fail(src, "attribute '" + name + "' is '" + value + "', which is not " + expected(rule->kind));

            a.value = enc->value;
            a.form = enc->form;
            attrs.push_back(a);
        }

        for (const AttrSpec& a : tables::kAttrs)
            if (a.element == type && a.required
                && std::find(seen.begin(), seen.end(), static_cast<uint32_t>(a.key)) == seen.end())
                fail(src, "is missing required attribute '" + std::string(attrName(a.key)) + "'");

        if (attrs.size() > UINT16_MAX)
            fail(src, "has more attributes than an element can hold");

        std::sort(attrs.begin(), attrs.end(), [](const Attribute& x, const Attribute& y) { return x.key < y.key; });
        return attrs;
    }

    Element textRun(std::string_view text)
    {
        Element e{};
        e.type = Element::Type::TEXT;
        e.text = intern(text);
        return e;
    }

    // Builds one element's record with its attribute and child runs placed; the caller places the record itself.
    Element emit(const Source& src, const Element::Type* parent)
    {
        const Element::Type type = resolveType(src, parent);
        const ElementSpec& spec = *find(type);

        if (parent && !allowsChildren(*parent, type))
            fail(src, "is not allowed here");

        Element rec{};
        rec.type = type;

        const std::vector<Attribute> attrs = encodeAttributes(src, type, spec);

        // Nested cmds continue their ancestors' path, one / per element; the whole path is what the grammar must hold.
        CmdScope cmdScope(cmdStack);
        if (const auto cmd = std::find_if(src.attributes.begin(), src.attributes.end(),
                [](const auto& a) { return a.first == attrName(Attr::CMD); });
            cmd != src.attributes.end())
        {
            std::string path = cmdStack.empty() ? std::string() : cmdStack.back() + "/";
            bool first = true;
            for (std::string_view w : splitSpaces(cmd->second))
            {
                path += (first ? "" : " ") + std::string(w);
                first = false;
            }
            cmdScope.push(std::move(path));
            if (cmdPaths) cmdPaths->push_back(cmdStack.back());
        }

        rec.attrOff = place(out.attributes, attrRuns, attrs, "attribute");
        rec.attrSiz = static_cast<uint16_t>(attrs.size());

        // Text-only content is one value to format, or a pattern; <raw> alone keeps its layout.
        if (spec.content & content::TEXT)
        {
            std::string text = src.text;
            for (const Source& c : src.children)
            {
                if (!c.isText()) fail(c, "cannot sit inside a text-only element");
                text += c.text;
            }

            rec.text = intern(type == Element::Type::RAW ? text : normalizeText(text));
            return rec;
        }

        std::vector<Element> kids;
        auto addText = [&](std::string_view raw)
        {
            const std::string text = normalizeText(raw);
            if (text.empty()) return;
            if (!allowsText(type)) fail(src, "holds text where only elements are allowed");
            kids.push_back(textRun(text));
        };

        addText(src.text);
        for (const Source& c : src.children)
        {
            if (c.isText()) addText(c.text);
            else kids.push_back(emit(c, &type));
        }

        if (kids.size() > UINT16_MAX)
            fail(src, "has more children than an element can hold");

        rec.childOff = place(out.elements, elementRuns, kids, "element");
        rec.childSiz = static_cast<uint16_t>(kids.size());
        return rec;
    }

    // Compiles one whole format; its root is placed as a run of one.
    uint32_t emitFormat(const Source& root)
    {
        if (root.element != ROOT_TAG)
            fail(root, "a show format's root must be <" + std::string(ROOT_TAG) + ">");

        const Element rec = emit(root, nullptr);
        return place(out.elements, elementRuns, std::vector<Element>{ rec }, "element");
    }
};
}

Output compile(command::CompileContext& ctx, const std::string& dir)
{
    namespace fs = std::filesystem;

    Output out;
    out.sourceHash = command::hashDir(dir, command::SHOW_EXT);

    FormatEmitter em(ctx, out);
    std::unordered_map<std::string, std::string> names; // Format name to the file that defined it.

    struct Loaded
    {
        std::string origin, name;
        Source root;
        Defines defs;
    };
    std::vector<Loaded> files;

    for (const std::string& path : command::sourceFiles(dir, command::SHOW_EXT))
    {
        const fs::path p(path);
        const std::string origin = p.filename().string();

        const std::string text = ::utils::readFile(path, "show::compiler");

        // An empty file is a placeholder, not a format.
        if (onlyWhitespace(text)) continue;

        Loaded f;
        f.origin = origin;
        try
        {
            f.root = ::utils::xml::parse(text);
        }
        catch (const std::exception& e)
        {
            throw std::runtime_error("show::compiler: '" + origin + "': " + e.what());
        }

        if (f.root.element != ROOT_TAG)
            throw std::runtime_error("show::compiler: '" + origin + "': a show format's root must be <"
                + std::string(ROOT_TAG) + ">");

        const auto nameAttr = std::find_if(f.root.attributes.begin(), f.root.attributes.end(),
            [](const auto& a) { return a.first == "name"; });
        if (nameAttr == f.root.attributes.end() || !isNcName(nameAttr->second))
            throw std::runtime_error("show::compiler: '" + origin + "': <" + std::string(ROOT_TAG)
                + "> is missing required attribute 'name'");
        f.name = nameAttr->second;

        f.defs = takeDefines(f.root, origin);
        files.push_back(std::move(f));
    }

    // Every define by name, with the file declaring it; a use falls back to these when its own file has none.
    std::unordered_map<std::string, std::vector<std::pair<std::string, const Source*>>> everywhere;
    for (const Loaded& f : files)
        for (const auto& [defName, def] : f.defs)
            everywhere[defName].emplace_back(f.origin, &def);

    for (Loaded& f : files)
    {
        em.origin = f.origin;

        const DefineLookup lookup{ f.defs, everywhere, f.origin };
        std::vector<std::string> stack;
        expandUses(f.root, lookup, stack, f.origin);

        const std::string& name = f.name;
        auto [it, fresh] = names.emplace(name, em.origin);
        if (!fresh)
            throw std::runtime_error("show::compiler: '" + em.origin + "' and '" + it->second
                + "' both define format '" + name + "'");

        out.cmdPaths.push_back({ name, {} });
        em.cmdPaths = &out.cmdPaths.back().paths;

        const uint32_t rootIdx = em.emitFormat(f.root);
        out.formats.push_back({ utils::tokenHash(name), ctx.strings.intern(name), rootIdx });
    }

    // Sorted by hash for a binary search; two names sharing one would make one unreachable.
    std::sort(out.formats.begin(), out.formats.end(),
        [](const Format& a, const Format& b) { return a.nameHash < b.nameHash; });

    for (size_t i = 1; i < out.formats.size(); ++i)
        if (out.formats[i].nameHash == out.formats[i - 1].nameHash)
            throw std::runtime_error("show::compiler: formats '"
                + std::string(ctx.strings.text(out.formats[i - 1].nameId)) + "' and '"
                + std::string(ctx.strings.text(out.formats[i].nameId)) + "' hash alike; rename one");

    return out;
}
}
