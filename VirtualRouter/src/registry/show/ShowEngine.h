/**
 * @file ShowEngine.h
 * @brief The layout engine behind show output: lines, key/value blocks, legends and tables with styled cells.
 * @ingroup SHOW
 */

#ifndef SHOW_ENGINE_H
#define SHOW_ENGINE_H

#include <variant>

#include "ShowSpecs.hpp"
#include "ShowText.hpp"

namespace show::formatter
{
/**
 * @brief One rendered output line.
 *
 * A wrapped composition or a multi-line raw block produces several lines that share one @c record, so a consumer can
 * tell which lines belong together (JSON list elements, say) without re-parsing the text.
 */
struct Line
{
    std::string text;                   ///< The line's text, with the current indent already applied.
    uint32_t record = 0;                ///< The logical record this line belongs to; continuation lines share it.
    bool raw = false;                   ///< True for lines emitted through raw(), which keep their trailing spaces.
    std::vector<StyleRun> styles;       ///< Style runs over @c text, as half-open byte ranges.

    /**
     * @brief Splits the line into maximal runs of one style, unstyled gaps included.
     * @return At least one segment; adjacent runs of equal style are merged, and unstyled text between runs is reported.
     */
    std::vector<Segment> segments() const;
};

/// @brief Rendering constraints for one show.
struct Options
{
    size_t width = 80;                  ///< Terminal width tables fit into; 0 means unknown.
};

/// @brief The finished lines of one show, as plain text or as styled segments.
struct Output
{
    std::vector<Line> lines;            ///< Every line, in emission order.

    /// @brief All lines joined with a newline after each, including the last.
    std::string str() const;

    /// @brief The segments of every line, each followed by an unstyled newline segment.
    std::vector<Segment> segments() const;
};

/// @brief What sectionBegin() saved so sectionEnd() can restore the indent, line numbering and sink position.
struct SectionState
{
    SectSpec spec;                      ///< The section's layout, whose empty-mode and blank rules sectionEnd() applies.
    size_t mark = 0;                    ///< Sink position before the heading, where a dropped section truncates back to.
    size_t bodyMark = 0;                ///< Sink position after the heading, so an empty body can be detected.
    size_t savedIndent = 0;             ///< Indent before the section added its own; restored by sectionEnd().
    size_t linenoNext = 0;              ///< Line counter before the section, restored when a DROP discards it.
};

/// @brief Line numbering in effect for the lines emitted while it is active.
struct LinenoState
{
    bool active = false;                ///< Whether emitted lines are prefixed with their number.
    size_t width = 0;                   ///< Columns the number field occupies, right-aligned.
    size_t next = 1;                    ///< Number the next emitted line receives.
};

/**
 * @brief Collects one show's output line by line, wrapping, indenting and aligning it as it goes.
 * @ingroup SHOW
 *
 * Everything goes in through the emit helpers below and comes out of finish(); nothing is written to the terminal
 * directly. Indentation, line numbering and key/value blocks nest in strict stack order, so each Push must be matched
 * by its Pop before the next sibling begins: a kv block cannot span an indent or line-numbering change.
 *
 * Key/value blocks are held back until kvBlockEnd() so the keys at each indent level can be padded to the widest one;
 * a Table measures its own columns and writes its rows only when it flushes. Not thread-safe; one Builder renders one
 * show.
 */
class Builder
{
public:
    /// @brief A builder that lays out for @p options; its width is what tables and separators size themselves to.
    explicit Builder(Options options = {}) : opts(options) {}

    SHOW_ENGINE ~Builder();
    Builder(const Builder&) = delete;
    Builder& operator=(const Builder&) = delete;

    /// @brief The constraints the builder was constructed with.
    const Options& options() const noexcept { return opts; }

    /// @brief Columns of indentation prefixed to every line emitted now.
    size_t indent() const noexcept { return indentWidth; }

    /// @brief Columns left on a line after the current indent; 0 when the terminal width is unknown.
    size_t avail() const noexcept;

    /**
     * @brief Emits one logical line, keeping any newlines it contains as continuation lines.
     *
     * The text is not wrapped to the terminal; only its own newlines break it.
     * @param content The text, plus the extra indent its continuation lines take beyond the current indent.
     */
    SHOW_ENGINE void line(Composition content);

    /**
     * @brief Emits prose word-wrapped to the width left after the current indent.
     * @param content The text; its hang is the extra indent every line but the first takes.
     */
    SHOW_ENGINE void prose(Composition content);

    /// @brief Emits @p count empty records, that is @p count blank lines.
    SHOW_ENGINE void blank(size_t count = 1);

    /**
     * @brief Emits a rule made of @p pattern repeated to the requested width.
     * @param pattern Text to repeat; a partial copy closes the last gap when it does not divide the width.
     * @param width Columns to fill, or TERMINAL for the remaining width and TABLE for the last table's width.
     */
    SHOW_ENGINE void separator(std::string_view pattern, Width width);

    /**
     * @brief Emits preformatted text: its lines are not wrapped, and their trailing spaces are kept.
     * @param text The lines; one trailing newline is dropped instead of producing an empty last line.
     * @param indented Whether the current indent is prefixed to each line.
     */
    SHOW_ENGINE void raw(std::string_view text, bool indented);

    /**
     * @brief Adds one key/value entry, aligned once the enclosing kv block closes.
     *
     * Outside a kv block the entry is written immediately, left at the current indent with no key alignment, and the
     * KvSpec rules never apply to it.
     * @param key The text on the left, measured for the alignment.
     * @param separator The text between key and value, placed after the padded key (or before it, for KvSpec::sepFirst).
     * @param value The text on the right; wrapped continuations align under it, and an empty value writes key and
     *        separator alone.
     */
    SHOW_ENGINE void kv(std::string_view key, std::string_view separator, Composition value);

    /// @brief Shifts the indent by @p columns, or to it when @p absolute; returns the prior value for indentPop().
    size_t indentPush(size_t columns, bool absolute) noexcept;

    /// @brief Restores the indent to a value indentPush() returned.
    void indentPop(size_t saved) noexcept { indentWidth = saved; }

    /**
     * @brief Opens a section: an optional blank line, the heading, then @c spec.indentWidth more indent for the body.
     * @param spec The section's layout; its empty-mode and blank-after rules are applied by sectionEnd().
     * @param heading The heading line, written at the current indent; unset when the section has none.
     * @return The state to hand to sectionEnd().
     */
    SHOW_ENGINE SectionState sectionBegin(const SectSpec& spec, std::optional<Composition> heading);

    /**
     * @brief Closes a section, applying its empty-body rule and any trailing blank line.
     *
     * A body that emitted nothing is discarded together with the heading, replaced by the spec's message, or left
     * alone, per @c SectSpec::emptyMode.
     * @param state The value sectionBegin() returned for this section.
     */
    SHOW_ENGINE void sectionEnd(const SectionState& state);

    /**
     * @brief Opens a key/value block: kv() entries are held back until the block closes.
     * @param spec Where values start, the minimum key width and the gap after the key.
     */
    SHOW_ENGINE void kvBlockBegin(const KvSpec& spec);

    /// @brief Writes the held-back entries, padding keys at each indent to the widest one; a block must be open.
    SHOW_ENGINE void kvBlockEnd();

    /**
     * @brief Starts line numbering in a field @p width columns wide, or stops it when @p width is 0.
     *
     * Must be called outside a kv block.
     * @param width Columns the number field occupies.
     * @return The prior state, to hand to linenoPop().
     */
    SHOW_ENGINE LinenoState linenoPush(size_t width);

    /// @brief Restores line numbering to a state linenoPush() returned, carrying on from the current number.
    SHOW_ENGINE void linenoPop(const LinenoState& saved);

    /**
     * @brief Appends one line, or queues it when a kv block is open.
     * @param text The line; trailing spaces are stripped unless @p isRaw.
     * @param isRaw Keeps the line byte for byte, without stripping its trailing spaces.
     * @param newRecord Whether the line starts a new record rather than continuing the previous one.
     */
    SHOW_ENGINE void emit(StyledText text, bool isRaw, bool newRecord);

    /**
     * @brief Appends several lines as one record.
     * @param texts The lines, in order; the first starts the record and the rest continue it.
     * @param isRaw Whether each line is emitted raw, as in emit().
     */
    SHOW_ENGINE void emitRecord(std::vector<StyledText> texts, bool isRaw = false);

    /// @brief Records the total width of the last table written, for a separator that fills it.
    void setLastTableWidth(size_t width) noexcept { tableWidth = width; }

    /// @brief Total width of the last table written, which Width::TABLE separators fill.
    size_t lastTableWidth() const noexcept { return tableWidth; }

    /**
     * @brief Ends the show and takes the collected lines out, leaving the builder empty.
     *
     * Every kv block must be closed first.
     * @return The rendered lines in emission order.
     */
    SHOW_ENGINE Output finish();

private:
    /// @brief A line waiting in an open kv block, kept as-is until the block's key widths are known.
    struct PendingLine
    {
        StyledText text;
        bool raw = false;
        bool newRecord = true;
    };

    /// @brief A key/value entry waiting in an open kv block.
    struct PendingKeyValue
    {
        size_t indent = 0;              ///< Indent in effect when the entry was added; keys align per level.
        std::string key;
        std::string separator;
        StyledText value;
    };

    using Pending = std::variant<PendingLine, PendingKeyValue>;

    /// @brief The entries of one open kv block, with the spec they will be written under.
    struct KvBlock
    {
        KvSpec spec;
        std::vector<Pending> items;
    };

    /// @brief Emits @p text as one record, indenting every line but the first to @p continuationColumn.
    SHOW_ENGINE void emitContinued(StyledText text, size_t continuationColumn);

    /// @brief Writes one key/value entry with its key padded to @p keyColumns, separator before or after it.
    SHOW_ENGINE void writeKv(const PendingKeyValue& entry, bool sepFirst, size_t keyColumns);

    /// @brief The widest key-plus-separator width of @p block, per indent level, as (indent, width) pairs.
    SHOW_ENGINE static std::vector<std::pair<size_t, size_t>> widestKeys(const KvBlock& block);

    /// @brief Entries currently held: the open block's items, or the emitted lines when no block is open.
    size_t sinkSize() const noexcept;

    /// @brief Drops entries down to @p size in the current sink, undoing a section that turned out empty.
    void sinkTruncate(size_t size);

    Options opts;
    std::vector<Line> lines;            ///< Finished lines, in emission order; finish() takes them out.
    std::vector<KvBlock> kvBlocks;      ///< Open key/value blocks, innermost last.
    LinenoState lineno;                 ///< Line numbering in effect for the next emitted line.
    size_t indentWidth = 0;             ///< Indent prefixed to every emitted line.
    size_t tableWidth = 0;              ///< Width of the last table written, for Width::TABLE separators.
    uint32_t record = 0;                ///< Record index assigned to the next new record.
};

/**
 * @brief A legend: a heading followed by code/description pairs, aligned on the widest code.
 * @ingroup SHOW
 *
 * Entries are collected first and written to the Builder as a single record by finish(), because the codes can only be
 * aligned once the widest one is known. Nothing is written before finish(), and the legend writes at the builder's
 * indent at that moment.
 */
class Legend
{
public:
    /**
     * @brief A legend that will write to @p builder, under @p heading, laid out per @p spec.
     * @param builder The builder the finished legend is written to; it must outlive this object.
     * @param heading The title, on its own line or at the start of the first entry line.
     * @param spec Code wrapping, the code/description separator, and inline versus one-per-line layout.
     */
    SHOW_ENGINE Legend(Builder& builder, std::string_view heading, const LegendSpec& spec);

    SHOW_ENGINE ~Legend();
    Legend(const Legend&) = delete;
    Legend& operator=(const Legend&) = delete;

    /**
     * @brief Adds one code/description pair.
     * @param code The code, written inside the spec's codeOpen/codeClose and measured for alignment.
     * @param description The text after the separator; the legend itself does not wrap it.
     */
    SHOW_ENGINE void entry(std::string_view code, Composition description);

    /// @brief Ends the current output line after the entry added last, whatever the inline layout would do.
    SHOW_ENGINE void brk();

    /**
     * @brief Writes the heading and all entries to the builder as one record.
     *
     * Entries move to a new line at the terminal edge, at the spec's per-line limit, or after an entry marked by brk().
     * A legend with no entries writes the heading only when LegendSpec::keepHeadingOn is set.
     */
    SHOW_ENGINE void finish();

private:
    struct Entry
    {
        std::string code;
        StyledText description;
        bool breakAfter = false;        ///< Set by brk(): no further entry shares this one's output line.
    };

    /// @brief One entry as code and description, with the code padded to @p codeWidth when codes are aligned.
    StyledText renderEntry(const Entry& entry, size_t codeWidth) const;

    Builder& out;                       ///< Where finish() writes the rendered legend.
    std::string title;                  ///< The heading, trimmed of trailing spaces when written.
    LegendSpec layout;                  ///< Code wrapping, separator and line-breaking rules.
    std::vector<Entry> entries;         ///< The pairs added so far, in order.
};

/**
 * @brief A table whose column widths are measured from its rows, then shrunk to fit the terminal when it flushes.
 * @ingroup SHOW
 *
 * Columns and column groups are declared first, then rows of cells. Every row is held in memory until flush(), which
 * measures the visible columns (respecting each ColSpec's width bounds and header), shrinks the widest shrinkable ones
 * until the table fits the builder's available width, and writes header and rows as records. flush() is idempotent but
 * is not called by the destructor, so a table that is never flushed renders nothing.
 */
class Table
{
public:
    /**
     * @brief A table that will write to @p builder, laid out per @p spec.
     * @param builder The builder the table is written to; it must outlive this object.
     * @param spec Table-level gaps, header separator, prefix gutter and fit behaviour.
     */
    SHOW_ENGINE Table(Builder& builder, const TableSpec& spec);

    SHOW_ENGINE ~Table();
    Table(const Table&) = delete;
    Table& operator=(const Table&) = delete;

    /**
     * @brief Declares the next column; every column must be declared before the first row begins.
     * @param visible Whether the column renders; a column inside a hidden group is hidden regardless.
     * @param header Header text, one header line per newline, or empty for a column without a header.
     * @param spec Width bounds, alignment, overflow and continuation indent for this column.
     */
    SHOW_ENGINE void column(bool visible, std::string_view header, const ColSpec& spec);

    /**
     * @brief Opens a column group whose label spans the columns declared until groupEnd().
     * @param visible Whether the label renders; a group inside a hidden group is hidden regardless.
     * @param label The label, widened into its last column when it is wider than the columns it spans.
     * @param align Where the label sits over its span.
     * @return The group id to pass to groupEnd().
     */
    SHOW_ENGINE size_t groupBegin(bool visible, std::string_view label, Align align = Align::LEFT);

    /// @brief Closes the group @p id; groups nest, so they must be closed innermost first.
    SHOW_ENGINE void groupEnd(size_t id);

    /// @brief Adds free-form header lines, written above the column headers and indented with the table.
    SHOW_ENGINE void rawHeader(Composition text);

    /// @brief Starts a row; the entries below then apply to it until rowEnd().
    SHOW_ENGINE void rowBegin();

    /// @brief Ends the current row; flush() ends a row left open.
    SHOW_ENGINE void rowEnd();

    /**
     * @brief Adds the next column's cell.
     * @param content The cell's content; if it does not fit the measured column, the column's Overflow decides.
     */
    SHOW_ENGINE void cell(Composition content);

    /// @brief Adds an explicitly blank cell, advancing the row to the next column position.
    SHOW_ENGINE void cellEmpty();

    /// @brief Adds a skipped column position, which renders exactly like cellEmpty() but records the omission.
    SHOW_ENGINE void cellOmit();

    /// @brief Sets the row's text in the table's prefix gutter, left of the first column.
    SHOW_ENGINE void prefix(Composition content);

    /// @brief Sets the row's text after the last column, separated by TableSpec::suffixGapWidth.
    SHOW_ENGINE void suffix(Composition content);

    /**
     * @brief Adds a line under the current row, spanning the whole table.
     * @param indent Extra columns past the table's indent.
     * @param content The line's text.
     */
    SHOW_ENGINE void detailLine(size_t indent, Composition content);

    /// @brief Number of rows begun so far.
    size_t rowCount() const noexcept { return rows.size(); }

    /**
     * @brief Measures, fits and writes the table to the builder.
     *
     * Writes nothing when no column is visible, or when there are no rows and TableSpec::headerIfEmpty is off.
     * Calling it again after it has written does nothing.
     */
    SHOW_ENGINE void flush();

private:
    /// @brief What a cell holds; only PRESENT cells are measured and drawn.
    enum class CellState : uint8_t { OMITTED, EMPTY, PRESENT };

    /// @brief One declared column: its layout, whether it is visible, and its header lines.
    struct Column
    {
        ColSpec spec;
        bool visible = true;
        std::vector<std::string> header;
    };

    /// @brief One column group, spanning columns @c first up to but not including @c last.
    struct Group
    {
        std::string label;
        Align align = Align::LEFT;
        bool visible = true;
        size_t first = 0;               ///< Index of the first column declared inside the group.
        size_t last = 0;                ///< Index one past the last column declared inside the group.
        size_t depth = 0;               ///< Nesting level, 0 for a top-level group; sets the header line it draws on.
    };

    /// @brief One position in a row.
    struct Cell
    {
        CellState state = CellState::OMITTED;
        StyledText content;
    };

    /// @brief One row: a gutter prefix, the cells, a trailing suffix, and the detail lines under it.
    struct Row
    {
        StyledText prefix;
        StyledText suffix;
        std::vector<Cell> cells;
        std::vector<std::pair<size_t, StyledText>> details;
    };

    /// @brief The resolved column widths, gap widths and group spans one render draws from.
    struct Layout;

    /// @brief The row being filled; asserts that a row is open.
    Row& currentRow();

    /// @brief Resolves column widths from the specs, headers and rows, before fitting to the terminal.
    SHOW_ENGINE Layout measure() const;

    /// @brief Shrinks the widest shrinkable columns, one column at a time, until the table fits the available width.
    SHOW_ENGINE void fitToTerminal(Layout& layout) const;

    /// @brief The raw header lines, group labels and column headers, each aligned into the measured layout.
    SHOW_ENGINE std::vector<StyledText> renderHeader(const Layout& layout) const;

    /// @brief One row's lines: wrapped or truncated into its columns, followed by its detail lines.
    SHOW_ENGINE std::vector<StyledText> renderRow(const Layout& layout, const Row& row) const;

    /// @brief Measures, fits and emits the whole table.
    SHOW_ENGINE void render();

    Builder& out;                       ///< Where flush() writes the rendered table.
    TableSpec layoutSpec;               ///< Table-level gaps, header separator and fit behaviour.
    std::vector<Column> columns;        ///< Declared columns, in declaration order.
    std::vector<Group> groups;          ///< Declared groups, indexed by the id groupBegin() returned.
    std::vector<size_t> openGroups;     ///< Ids of the groups not yet closed, innermost last.
    std::vector<StyledText> rawHeaderLines; ///< Free-form header lines, drawn above the column headers.
    std::vector<Row> rows;              ///< Rows begun so far, measured at flush().
    bool inRow = false;                 ///< Whether a row is open and still accepting entries.
    bool flushed = false;               ///< Whether the table has already been written.
};
}

#endif // SHOW_ENGINE_H
