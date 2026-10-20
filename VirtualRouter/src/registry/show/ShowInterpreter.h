/**
 * TODO add doxy comment
 */

#ifndef SHOW_INTERPRETER_H
#define SHOW_INTERPRETER_H

#include <map>
#include <optional>
#include <utility>
#include "command/show/nodes/FormatNode.hpp"
#include "ShowContext.hpp"
#include "ShowExpression.h"
#include "ShowStructure.h"
#include "command/show/nodes/CmdCondition.hpp"

namespace show
{
namespace formatter
{
struct Composition;
class StyledText;
class Builder;
class Table;
}

template <typename T>
class TextCache
{
public:
    template <typename... Args>
    const T& get(std::string_view text, Args&&... args)
    {
        const auto key = std::make_pair(text.data(), text.size());
        auto it = entries.find(key);
        if (it == entries.end()) it = entries.emplace(key, T(text, std::forward<Args>(args)...)).first;
        return it->second;
    }

private:
    std::map<std::pair<const char*, size_t>, T> entries;
};

class Interpreter
{
public:
    Interpreter(formatter::Builder& o, ShowContext& values) : out(o), values(values) {}

    void render(Node root, std::span<const uint32_t> typed = {});

    /// @brief Also builds the format's structure into @p document while rendering; null (the default) builds none.
    void emitJson(JsonBuilder* document) { structure = StructureRecorder(document); }

private:
    void node(Node n);
    void children(Node n);
    void indented(Node n);
    void textLine(Node n, bool prose);
    void separator(Node n);
    void section(Node n);
    void kv(Node n);
    void legend(Node n);
    void table(Node n);
    void columns(Node n, formatter::Table& t);
    void row(Node n, formatter::Table& t);
    void rowParts(Node n, formatter::Table& t);
    void repeat(Node n);
    void list(Node n);

    Value listOf(Node n, uint32_t& scope) const;
    bool skipped(Node n) const;
    template <typename F>
    size_t each(Node n, F&& body) const;

    formatter::Composition compose(Node n) const;
    void inlineInto(Node n, formatter::StyledText& text) const;
    void inlineBody(Node n, formatter::StyledText& text) const;
    void joined(Node n, formatter::StyledText& text) const;
    void fitted(Node n, formatter::StyledText& text) const;

    bool visible(Node n) const;
    size_t matchLength(Node n) const;
    bool typed(std::string_view path) const;
    bool leadsTo(Node n) const;
    void settle(Node n);
    void interpolateInto(formatter::StyledText& out, std::string_view text) const;
    const Expression& expression(std::string_view body) const;
    std::string_view literal(Node n, Attr key) const;
    std::string attrText(Node n, Attr key) const;
    std::optional<uint32_t> attrNumber(Node n, Attr key) const;
    bool attrFlag(Node n, Attr key) const;

    // Puts the typed-word cursors back when a node is done with them.
    class WordsScope
    {
    public:
        explicit WordsScope(Interpreter& owner) : owner(owner), next(owner.next), unconsumed(owner.unconsumed) {}
        WordsScope(const WordsScope&) = delete;
        WordsScope& operator=(const WordsScope&) = delete;
        ~WordsScope()
        {
            owner.next = next;
            owner.unconsumed = unconsumed;
        }

    private:
        Interpreter& owner;
        size_t next, unconsumed;
    };

    formatter::Builder& out;
    StructureRecorder structure;         ///< Receives each section, entry, table and list as it renders; does nothing without a document.
    ShowContext& values;
    mutable TextCache<Expression> expressions;          ///< Each ${...} body, parsed once per render.
    mutable TextCache<cmdcond::Condition> conditions;   ///< Each if-cmd / unless-cmd text, parsed once per render.
    mutable TextCache<TextTemplate> templates;          ///< Each text with ${...} in it, split once per render.
    std::span<const uint32_t> words; ///< Hashes of the command words typed after the show action's own.
    size_t next = 0;                 ///< The first word no cmd has consumed yet.
    size_t unconsumed = 0;           ///< The first word the enclosing cmds left, whether or not settle() has passed over it.
};
}

#endif // SHOW_INTERPRETER_H
