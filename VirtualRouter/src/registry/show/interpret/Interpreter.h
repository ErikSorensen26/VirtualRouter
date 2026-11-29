/**
 * @file Interpreter.h
 * @brief Renders a compiled show format against a ShowContext into a layout Builder.
 * @ingroup SHOW
 */

/**
 * @defgroup SHOW Show Engine
 * @brief Renders `show` output from XML formats over prop trees, as styled text and as JSON.
 */

#ifndef SHOW_INTERPRETER_H
#define SHOW_INTERPRETER_H

#include <optional>
#include <span>
#include <string>

#include "command/show/nodes/FormatNode.hpp"
#include "registry/show/interpret/Attributes.h"
#include "registry/show/interpret/BoundRows.h"
#include "registry/show/data/Context.hpp"
#include "registry/show/interpret/InlineProgram.h"
#include "registry/show/interpret/Plan.h"
#include "registry/show/interpret/Scratch.hpp"
#include "registry/show/interpret/Structure.h"
#include "registry/show/format/Text.hpp"
#include "registry/show/interpret/TypedWords.hpp"

namespace show
{
namespace formatter
{
class Builder;
class Table;
}

/**
 * @brief Walks a compiled format and writes what it describes into a Builder.
 * @ingroup SHOW
 *
 * Elements read their data through the ShowContext's `${...}` expressions; `if-cmd` and `unless-cmd` choose among
 * a bundle's sections by the words typed after the show action's own. One Interpreter renders one show: its caches and
 * word cursors are per render, and it borrows the Builder and the context, which must outlive it.
 *
 * The walk is spread over Interpreter.cpp (elements, conditions and `cmd` matching), InterpreterBlocks.cpp,
 * InterpreterTables.cpp, InterpreterInline.cpp and RowWriter.cpp.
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
     * @brief Makes a table with at least @p rows rows write each row as it ends, instead of holding them all and writing at the end.
     *
     * Such a table has its rows produced twice: once only to measure them, so the columns are known before the first line
     * goes out, and once to write them. Its lines are the ones the table would have written, and memory is one row's worth.
     *
     * @param rows The shortest table that streams; 0 streams every table; SIZE_MAX (the default) none.
     */
    void setStreaming(size_t rows) noexcept { streamThreshold = rows; }

    /**
     * @brief Renders one format into the builder.
     *
     * @param root  Root element of the compiled format.
     * @param typedHashes Token hashes of the words typed after the show action's own, which `if-cmd`, `unless-cmd` and
     *              `cmd` match against to choose among a bundle's sections.
     */
    void render(Node root, std::span<const uint32_t> typedHashes = {});

    /**
     * @brief Chooses whether the next render also records its structure as JSON.
     *
     * @param document Receives the sections, tables and lists of the render as it goes; it must outlive the render.
     *                 Null (the default state) records nothing, so a plain text show pays no cost.
     */
    void emitJson(JsonBuilder* document) { structure = StructureRecorder(document); }

private:
    /// @brief Writes the rows of one BoundRows into a table, reading each name by position.
    class RowWriter;

    // ---- walking: which elements show, and in what order ----

    /// @brief Renders @p p itself: resolves its `cmd` match (if any) and dispatches on its element type.
    void node(const ElementPlan& p);

    /// @brief Renders every child of @p p, in order.
    void children(const ElementPlan& p);

    /**
     * @brief Whether @p p should render at all: its `if`/`unless`/`if-cmd`/`unless-cmd` conditions, then whether it matches or leads to the next typed word.
     *
     * Once every typed word has been consumed (or @p p's type cannot carry a `cmd`), only the conditions decide;
     * before that, an element carrying `cmd` must match the next word (matchLength()), and one that does not
     * must have a descendant that eventually would (leadsTo()).
     *
     * @param p Element to test.
     * @return True if it should render.
     */
    bool visible(const ElementPlan& p) const;

    /// @brief The element's own `if`, `unless`, `if-cmd` and `unless-cmd`.
    bool conditionsHold(const ElementPlan& p) const;

    /// @brief How many of the next typed words @p p's `cmd` path matches in full; 0 when it has none or they don't match.
    size_t matchLength(const ElementPlan& p) const;

    /// @brief True when some selectable descendant of @p p either matches the next typed word directly, or itself leads to one.
    bool leadsTo(const ElementPlan& p) const;

    /// @brief Passes over typed words that select nothing under @p p: each is a modifier for a cmd further down, not an error.
    void settle(const ElementPlan& p);

    /// @brief True when a visible SKIP child of @p p says this item/iteration should not be shown.
    bool skipped(const ElementPlan& p) const;

    /**
     * @brief Iterates @p p's list, entering each item into @ref values under its scope before calling @p body, skipping any skipped() item.
     *
     * @param p    Plan of the node carrying the `in` attribute.
     * @param body Called once per shown item, with that item already entered into @ref values.
     * @return The number of items @p body was actually called for.
     */
    template <typename F>
    size_t each(const ElementPlan& p, F&& body) const;

    /**
     * @brief The list each() runs over: a list named by one plain prop is read in place; anything else (a call with an
     *        argument, an expression) is evaluated once into @p held. A single non-list value with text is one item.
     *
     * @param p The each() element.
     * @param held Storage for an evaluated list.
     * @param wrapped Storage for a single value wrapped as a list.
     * @return The list, in the context, @p held or @p wrapped; null when there is nothing to iterate.
     */
    const Value* listOf(const ElementPlan& p, Value& held, Value& wrapped) const;

    // ---- block elements ----

    /// @brief Renders an INDENT element: pushes the indent, renders its children, then restores it.
    void indented(const ElementPlan& p);

    /// @brief Renders a LINE or PROSE element as one composed line; its labelled inline elements are recorded as fields, and a line with none is recorded as free text.
    void textLine(const ElementPlan& p, bool prose);

    /// @brief Renders a RAW element's text as it is.
    void rawText(const ElementPlan& p);

    /// @brief Renders a SEP element: a rule sized to the table width, the terminal width, or a literal/expression width.
    void separator(const ElementPlan& p);

    /// @brief Renders a SECTION: its TITLE child (if visible) as the heading, then every other child inside it.
    void section(const ElementPlan& p);

    /// @brief Renders a KV block: each visible KV_E child as one key/separator/value line.
    void kv(const ElementPlan& p);

    /// @brief Renders a LEGEND: its BREAK and LEGEND_E children as entries, joined per the legend's spec.
    void legend(const ElementPlan& p);

    /// @brief Renders a REPEAT: its non-SKIP/EMPTY children once per item of the list, falling back to its EMPTY child when nothing was shown.
    void repeat(const ElementPlan& p);

    /// @brief Renders a LIST: one inline-composed line per item of the list.
    void list(const ElementPlan& p);

    /// @brief Renders the EMPTY child of a table or repeat that showed nothing; it is not part of the structure.
    void emptyFallback(const ElementPlan& p);

    // ---- tables ----

    /// @brief Renders a TABLE: its columns, THEAD/ROW/ROWS children, and the EMPTY fallback when no row was written.
    void table(const ElementPlan& p);

    /// @brief Writes the table's header lines and rows.
    void tableRows(const ElementPlan& p, formatter::Table& t);

    /// @brief Whether the table @p p writes its rows as they end (see setStreaming()).
    bool streamsTable(const ElementPlan& p);

    /// @brief Declares a TABLE's COL/TGROUP children as @p t's columns, recursing into nested groups.
    void columns(const ElementPlan& p, formatter::Table& t);

    /// @brief Declares one COL element.
    void column(const ElementPlan& p, formatter::Table& t);

    /// @brief Renders one ROW into @p t.
    void row(const ElementPlan& p, formatter::Table& t);

    /// @brief Renders a row's CELL/PREFIX/SUFFIX/DETAIL children into @p t.
    void rowParts(const ElementPlan& p, formatter::Table& t);

    /// @brief Renders one CELL into @p t and records it.
    void rowCell(const ElementPlan& p, formatter::Table& t);

    /**
     * @brief Renders a ROWS element's rows by binding every name its cells read to its column once, then reading by position.
     *
     * Used when nothing in a row needs the walker's per-item state: no `skip`, cells only, no typed word left to match,
     * and no JSON being recorded. A name that cannot be bound, and a child element the compiler left to the walker,
     * are evaluated as usual with the item entered for just that row.
     *
     * @param rows The ROWS element.
     * @param t Table to write to.
     * @return False, with nothing written, when the rows cannot be rendered this way.
     */
    bool rowsBound(const ElementPlan& rows, formatter::Table& t);

    /// @brief rowsBound()'s first half: the checks, the list of rows, and one bound cell per `<cell>`; false when it cannot bind.
    bool prepareBoundRows(const ElementPlan& rows, BoundRows& bound) const;

    /// @brief Writes every row of @p bound; a measure-only table measures them instead.
    void writeBoundRows(BoundRows& bound, formatter::Table& t) const;

    // ---- inline content ----

    /// @brief Builds @p p's inline content as a Composition, carrying its `hang` indent when @p p is a HANG element.
    formatter::Composition compose(const ElementPlan& p) const;

    /**
     * @brief Appends @p p's rendered inline content to @p text, wrapped in its bracket pair and style, if any.
     *
     * Dispatches on @p p's type: TEXT interpolates its own text; TAB pads to a column and prints nothing; with no typed
     * word left to match, a compiled program runs; otherwise walkInline() renders it.
     *
     * @param p Element to render.
     * @param text Text appended to.
     */
    void inlineInto(const ElementPlan& p, formatter::StyledText& text) const;

    /// @brief inlineInto() without a program: brackets, the content by type, the label and the style.
    void walkInline(const ElementPlan& p, formatter::StyledText& text) const;

    /// @brief Records the text of a labelled element, from @p from on, as a field of the line being composed.
    void recordLabel(const ElementPlan& p, const formatter::StyledText& text, size_t from) const;

    /// @brief Appends @p p's own text (interpolated) if it has any, else every visible, non-SKIP child's inlineInto() result in turn.
    void inlineBody(const ElementPlan& p, formatter::StyledText& text) const;

    /// @brief Appends inlineBody() once per item of the list, with @p p's `sep` attribute text between items.
    void joined(const ElementPlan& p, formatter::StyledText& text) const;

    /// @brief Appends inlineBody() padded with spaces to @p p's `width`, left/right/centered per @p p's element type (PAD/RJUST/CENTER); never cuts the content.
    void fitted(const ElementPlan& p, formatter::StyledText& text) const;

    /// @brief Writes a DURATION element's whole seconds in its `style`; without one, the content is written as it is.
    void durationInto(const ElementPlan& p, formatter::StyledText& text) const;

    /// @brief Appends @p p's own text to @p text, interpolating any `${...}` expressions it contains; a plain copy when there are none.
    void interpolateInto(formatter::StyledText& text, const ElementPlan& p) const;

    /// @brief Runs a compiled program, appending to @p text.
    void run(const InlineProgram& program, formatter::StyledText& text) const { runOps(program, text.buffer(), &text); }

    /// @brief Runs a plain program, appending to @p buffer.
    void runPlain(const InlineProgram& program, std::string& buffer) const { runOps(program, buffer, nullptr); }

    /// @brief run() and runPlain(): the ops appended to @p buffer, which belongs to @p text, or is never styled when that is null.
    void runOps(const InlineProgram& program, std::string& buffer, formatter::StyledText* text) const;

    formatter::Builder& out;
    ShowContext& values;
    mutable PlanStore plans;                   ///< Each visited element, resolved once.
    mutable InlineCompiler compiler{plans};    ///< Each compiled element.
    AttributeReader attrs{plans, values};
    mutable ScratchPool scratch;
    mutable StructureRecorder structure;       ///< Receives each section, entry, table and list as it renders; does nothing without a document.
    mutable bool recordLabels = false;         ///< True while a line is composed: its labelled inline elements are recorded as fields.
    mutable size_t labelsRecorded = 0;         ///< How many labelled inline elements the line being composed has recorded.
    size_t streamThreshold = SIZE_MAX;         ///< See setStreaming().
    TypedWords typed;
};

template <typename F>
size_t Interpreter::each(const ElementPlan& p, F&& body) const
{
    Value held, wrapped;
    const Value* list = listOf(p, held, wrapped);
    if (!list) return 0;

    size_t shown = 0;
    for (size_t i = 0; i < list->items.size(); ++i)
    {
        values.enter(p.scope, i, &list->items[i]);
        if (!skipped(p))
        {
            body();
            ++shown;
        }
        values.leave();
    }
    return shown;
}
}

#endif // SHOW_INTERPRETER_H
