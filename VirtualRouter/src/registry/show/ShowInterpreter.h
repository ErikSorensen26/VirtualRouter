/**
 * @file ShowInterpreter.h
 * @brief Renders a compiled show format against a ShowContext into a layout Builder.
 * @ingroup SHOW
 */

/**
 * @defgroup SHOW Show Engine
 * @brief Renders `show` output from XML formats over prop trees, as styled text and as JSON.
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
#include "command/show/nodes/CmdCondition.h"

namespace show
{
namespace formatter
{
struct Composition;
class StyledText;
class Builder;
class Table;
}

/**
 * @brief Remembers the parsed form of each text a render reads, so a loop over rows parses each text once.
 * @ingroup SHOW
 *
 * Entries are keyed by the text's address and length, not its contents: the texts live in the compiled format, which
 * outlives the render, so the same text is always the same bytes. It must never be given a temporary string.
 *
 * @tparam T Parsed type, constructible from the text followed by any extra arguments to get().
 */
template <typename T>
class TextCache
{
public:
    /**
     * @brief The parsed form of @p text, built on first use.
     *
     * @param text Text in storage that outlives the cache.
     * @param args Extra constructor arguments, used only the first time.
     * @return A reference that stays valid for the life of the cache.
     */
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

/**
 * @brief Walks a compiled format and writes what it describes into a Builder.
 * @ingroup SHOW
 *
 * Elements read their data through the ShowContext's `${...}` expressions; `if-cmd` and `unless-cmd` choose among
 * a bundle's sections by the words typed after the show action's own. One Interpreter renders one show: its caches and
 * word cursors are per render, and it borrows the Builder and the context, which must outlive it.
 */
class Interpreter
{
public:
    /**
     * @brief An interpreter that writes into @p o and reads props from @p values.
     *
     * @param o      Layout builder that receives the output; it must outlive the interpreter.
     * @param values Source of the `${...}` names; it must outlive the interpreter.
     */
    Interpreter(formatter::Builder& o, ShowContext& values) : out(o), values(values) {}

    /**
     * @brief Renders one format into the builder.
     *
     * @param root  Root element of the compiled format.
     * @param typed Token hashes of the words typed after the show action's own, which `if-cmd`, `unless-cmd` and `cmd`
     *              match against to choose among a bundle's sections.
     */
    void render(Node root, std::span<const uint32_t> typed = {});

    /**
     * @brief Chooses whether the next render also records its structure as JSON.
     *
     * @param document Receives the sections, tables and lists of the render as it goes; it must outlive the render.
     *                 Null (the default state) records nothing, so a plain text show pays no cost.
     */
    void emitJson(JsonBuilder* document) { structure = StructureRecorder(document); }

private:
    /// @brief Renders @p n itself: resolves its `cmd` match (if any) and dispatches on its element type.
    void node(Node n);

    /// @brief Renders every child of @p n, in order.
    void children(Node n);

    /// @brief Renders an INDENT element: pushes the indent, renders its children, then restores it.
    void indented(Node n);

    /// @brief Writes a DURATION element's whole seconds in its `style`; a value that is not a plain number, or the `short` style, is written as it is.
    void durationInto(Node n, formatter::StyledText& text) const;

    /// @brief Renders a LINE or PROSE element as one composed line; its labelled inline elements are recorded as fields, and a line with none is recorded as free text.
    void textLine(Node n, bool prose);

    /// @brief Renders a SEP element: a rule sized to the table width, the terminal width, or a literal/expression width.
    void separator(Node n);

    /// @brief Renders a SECTION: its TITLE child (if visible) as the heading, then every other child inside it.
    void section(Node n);

    /// @brief Renders a KV block: each visible KV_E child as one key/separator/value line.
    void kv(Node n);

    /// @brief Renders a LEGEND: its BREAK and LEGEND_E children as entries, joined per the legend's spec.
    void legend(Node n);

    /// @brief Renders a TABLE: its columns, THEAD/ROW/ROWS children, and the EMPTY fallback when no row was written.
    void table(Node n);

    /// @brief Renders a TABLE's COL/TGROUP children into @p t's column spec, recursing into nested groups.
    void columns(Node n, formatter::Table& t);

    /// @brief Renders one ROW into @p t, between @c rowBegin/@c rowEnd.
    void row(Node n, formatter::Table& t);

    /// @brief Renders a row's CELL/PREFIX/SUFFIX/DETAIL children into @p t, recording visible cells to @ref structure.
    void rowParts(Node n, formatter::Table& t);

    /// @brief Renders a REPEAT: its non-SKIP/EMPTY children once per item of @ref listOf, falling back to its EMPTY child when nothing was shown.
    void repeat(Node n);

    /// @brief Renders a LIST: one inline-composed line per item of @ref listOf.
    void list(Node n);

    /**
     * @brief Evaluates @p n's `in="..."` expression into the list @ref each iterates, and the scope name each item is entered under.
     *
     * A singular (non-list) result with text is wrapped into a one-item list, so an element written for a
     * singleton value still iterates once rather than being special-cased by its callers.
     *
     * @param n     Node carrying the `in` attribute.
     * @param[out] scope Set to the token hash of the expression body, which @ref ShowContext::enter uses as the item's scope key.
     * @return The list to iterate; empty (not a list) when @p n carries no `in` attribute.
     */
    Value listOf(Node n, uint32_t& scope) const;

    /// @brief True when a visible SKIP child of @p n says this item/iteration should not be shown.
    bool skipped(Node n) const;

    /**
     * @brief Iterates @ref listOf's items, entering each into @ref values under its scope before calling @p body, skipping any @ref skipped item.
     *
     * @param n    Node carrying the `in` attribute @ref listOf reads.
     * @param body Called once per shown item, with that item already entered into @ref values.
     * @return The number of items @p body was actually called for.
     */
    template <typename F>
    size_t each(Node n, F&& body) const;

    /// @brief Builds @p n's inline content as a Composition, carrying its `hang` indent when @p n is a HANG element.
    formatter::Composition compose(Node n) const;

    /**
     * @brief Appends @p n's rendered inline content to @p text, wrapped in its bracket pair and style, if any.
     *
     * Dispatches on @p n's type: TEXT interpolates its own text; TAB pads to a column and prints nothing;
     * JOIN, PAD/RJUST/CENTER go through @ref joined / @ref fitted; everything else falls through to @ref inlineBody.
     */
    void inlineInto(Node n, formatter::StyledText& text) const;

    /// @brief Appends @p n's own text (interpolated) if it has any, else every visible, non-SKIP child's @ref inlineInto result in turn.
    void inlineBody(Node n, formatter::StyledText& text) const;

    /// @brief Appends @ref inlineBody once per item of @ref listOf, with @p n's `sep` attribute text between items.
    void joined(Node n, formatter::StyledText& text) const;

    /// @brief Appends @ref inlineBody padded with spaces to @p n's `width`, left/right/centered per @p n's element type (PAD/RJUST/CENTER); never cuts the content.
    void fitted(Node n, formatter::StyledText& text) const;

    /**
     * @brief Whether @p n should render at all: its `if`/`unless`/`if-cmd`/`unless-cmd` conditions, then whether it matches or leads to the next typed word.
     *
     * Once every typed word has been consumed (or @p n's type cannot carry a `cmd`), this always returns true;
     * before that, an element carrying `cmd` must match the next word (@ref matchLength), and one that does not
     * must have a descendant that eventually would (@ref leadsTo).
     */
    bool visible(Node n) const;

    /**
     * @brief How many of the next untried typed words @p n's `cmd` attribute matches in full; 0 when @p n has none or they don't match.
     *
     * `cmd` is a space-separated path of keywords; every one must match the corresponding typed word in order
     * for any length to be returned.
     */
    size_t matchLength(Node n) const;

    /// @brief Evaluates @p condition (an `if-cmd`/`unless-cmd` body) against the words left unconsumed by any enclosing cmd.
    bool typed(std::string_view path) const;

    /// @brief True when some selectable descendant of @p n either matches the next typed word directly, or itself leads to one.
    bool leadsTo(Node n) const;

    /**
     * @brief Advances @ref next past typed words that select nothing under @p n, so the next match attempt starts at one that might.
     *
     * A word consumed this way is a modifier for a cmd further down the tree, not an error; @ref unconsumed is
     * left behind at the words an enclosing cmd already passed over, so @ref typed still sees them.
     */
    void settle(Node n);

    /// @brief Appends @p text to @p out, interpolating any `${...}` expressions it contains; a plain copy when there are none.
    void interpolateInto(formatter::StyledText& out, std::string_view text) const;

    /// @brief The parsed form of a `${...}` expression body, cached per render.
    const Expression& expression(std::string_view body) const;

    /// @brief @p n's @p key attribute's literal text; empty when @p n has no such attribute or it is not a literal.
    std::string_view literal(Node n, Attr key) const;

    /// @brief @p n's @p key attribute as text: the literal as-is, or an expression's evaluated text; empty otherwise.
    std::string attrText(Node n, Attr key) const;

    /// @brief @p n's @p key attribute as a number: the literal value, or an expression's evaluated text parsed as one; nullopt otherwise or on a parse failure.
    std::optional<uint32_t> attrNumber(Node n, Attr key) const;

    /// @brief @p n's @p key attribute as a boolean: an expression's truth, a keyword other than "false", or a nonzero literal.
    bool attrFlag(Node n, Attr key) const;

    /**
     * @brief Puts the typed-word cursors back when a node is done with them.
     *
     * Descending into a `cmd` element consumes the typed words it matched for its own children; leaving it must hand
     * the same words back to its siblings, which are matched against them again.
     */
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
    mutable StructureRecorder structure; ///< Receives each section, entry, table and list as it renders; does nothing without a document.
    mutable bool recordLabels = false;   ///< True while a line is composed: its labelled inline elements are recorded as fields.
    mutable size_t labelsRecorded = 0;   ///< How many labelled inline elements the line being composed has recorded.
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
