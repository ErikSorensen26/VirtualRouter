/**
 * @file Table.h
 * @brief A table whose columns are measured from its rows and fitted to the terminal.
 * @ingroup SHOW
 */

#ifndef SHOW_TABLE_H
#define SHOW_TABLE_H

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "registry/show/format/LineBuilder.h"

namespace show::formatter
{
/**
 * @brief A table whose column widths are measured from its rows, then shrunk to fit the terminal when it flushes.
 * @ingroup SHOW
 *
 * Columns and column groups are declared first, then rows of cells. Outside streaming mode (see beginStreaming()) every row is held in memory until flush(), which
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

    /// @brief Makes room for @p rows more rows of @p columns cells each, so a table that knows its size grows its storage once.
    /// @p bytesPerRow is the estimated text of a row (0 for a guess from the column count); half as much again is reserved.
    void reserveRows(size_t rows, size_t columns, size_t bytesPerRow = 0);

    /// @brief Starts a row; the entries below then apply to it until rowEnd().
    SHOW_ENGINE void rowBegin();

    /// @brief Ends the current row; flush() ends a row left open.
    SHOW_ENGINE void rowEnd();

    /// @brief Adds the next column's cell from @p content, copying it into the table's pool so the caller can reuse the value at once.
    SHOW_ENGINE void cell(const StyledText& content);

    /// @brief The text pool a cell can be written straight into: note its size, append the cell, then call commitStaged() with that size.
    std::string& stage() noexcept { return pool; }

    /// @brief Adds the next column's cell: whatever was appended to stage() since it was @p from bytes long.
    SHOW_ENGINE void commitStaged(size_t from);

    /// @brief Adds an explicitly blank cell, advancing the row to the next column position.
    SHOW_ENGINE void cellEmpty();

    /// @brief Adds a skipped column position; it renders exactly like cellEmpty().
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
    size_t rowCount() const noexcept { return streaming ? streamedRows : rows.size(); }

    /**
     * @brief Measures the rows that follow and throws them away, keeping only the widest cell of each column.
     *
     * A streaming table runs this once before its first line so its columns are exact; beginStreaming() ends it.
     */
    void beginMeasuring() noexcept { measureOnly = true; }

    /// @brief Whether rows are being measured and thrown away.
    bool measuring() const noexcept { return measureOnly; }

    /**
     * @brief Ends a measure-only run and starts writing: the layout is settled from what was measured, the header is written,
     *        and from here on every row is written the moment it ends and then forgotten.
     *
     * The widths are exactly those flush() would have worked out from the rows, so the lines are the same ones. The rows that
     * follow must be the rows that were measured.
     *
     * @return False when the table writes nothing (no visible column, or no rows and no header for an empty table).
     */
    SHOW_ENGINE bool beginStreaming();

    /// @brief Folds a measured run of @p count rows, whose widest cells are @p widest, into what this table has measured so far.
    void mergeMeasured(const std::vector<size_t>& widest, size_t count);

    /**
     * @brief Measures, fits and writes the table to the builder.
     *
     * Writes nothing when no column is visible, or when there are no rows and TableSpec::headerIfEmpty is off.
     * Calling it again after it has written does nothing.
     */
    SHOW_ENGINE void flush();

private:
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

    /// @brief A styled text stored in the table's pools: bytes in @c pool, runs (relative to the text) in @c runPool.
    struct Stored
    {
        uint32_t off = 0, len = 0;      ///< The text, as a range of @c pool.
        uint32_t runOff = 0, runCount = 0; ///< Its style runs, as a range of @c runPool.
    };

    /// @brief The length that marks a cell as absent: omitted by the format, or empty.
    static constexpr uint32_t ABSENT = UINT32_MAX;

    /// @brief One position in a row: its text in @c pool, or ABSENT. Eight bytes, since a table holds one per cell.
    struct Cell
    {
        uint32_t off = 0, len = ABSENT;
        bool present() const noexcept { return len != ABSENT; }
    };

    /// @brief The style runs of one cell, kept apart so that the cells without any (nearly all) carry none.
    struct CellRuns
    {
        uint32_t cell = 0;              ///< Index in @c cells.
        uint32_t runOff = 0, runCount = 0; ///< Its runs, as a range of @c runPool.
    };

    /// @brief A line under a row, spanning the table.
    struct Detail
    {
        size_t indent = 0;
        Stored at;
    };

    /// @brief What only some rows have: a gutter prefix, a suffix, detail lines.
    struct Extra
    {
        Stored prefix, suffix;
        uint32_t detailBegin = 0, detailCount = 0;
    };

    /// @brief The value of Row::extra for a row with none.
    static constexpr uint32_t NO_EXTRA = UINT32_MAX;

    /// @brief One row: its cells are a consecutive range of the table's flat array, so a row owns no allocation.
    struct Row
    {
        uint32_t cellBegin = 0, cellCount = 0;
        uint32_t extra = NO_EXTRA;      ///< Index in @c extras, or NO_EXTRA.
    };

    /// @brief The extras of @p row, or empty ones.
    const Extra& extraOf(const Row& row) const noexcept;

    /// @brief The extras of @p row, made on first use.
    Extra& extraFor(Row& row);

    /// @brief Cell @p index of the table as a stored text with its runs.
    Stored storedCell(uint32_t index) const;

    /// @brief The resolved column widths, gap widths and group spans one render draws from.
    struct Layout;

    /// @brief The arrays of the last table this thread finished, kept so the next starts with room (see ~Table()).
    struct Spare
    {
        std::vector<Row> rows;
        std::vector<Cell> cells;
        std::string pool;
        std::vector<StyleRun> runPool;
        StyledText lineScratch;
    };

    /// @brief This thread's spare storage.
    static Spare& spareStorage();

    /// @brief The row being filled; asserts that a row is open.
    Row& currentRow();

    /// @brief The widest line of every column's cells, measured rows included.
    std::vector<size_t> widestCells() const;

    /// @brief Resolves column widths from the specs, headers and rows, before fitting to the terminal.
    SHOW_ENGINE Layout measure() const;

    /// @brief Finds the slots each visible group spans, widening the last one for a label wider than its span.
    void spanGroups(Layout& layout) const;

    /// @brief Shrinks the widest shrinkable columns, one column at a time, until the table fits the available width.
    SHOW_ENGINE void fitToTerminal(Layout& layout) const;

    /// @brief The raw header lines, group labels and column headers, each aligned into the measured layout.
    SHOW_ENGINE std::vector<StyledText> renderHeader(const Layout& layout) const;

    /// @brief The group label lines, outermost level first.
    void appendGroupLines(const Layout& layout, std::vector<StyledText>& header) const;

    /// @brief The column header lines.
    void appendTitleLines(const Layout& layout, std::vector<StyledText>& header) const;

    /// @brief The separator rule under the column headers.
    StyledText headerRule(const Layout& layout) const;

    /// @brief One row's lines: wrapped or truncated into its columns, followed by its detail lines.
    SHOW_ENGINE std::vector<StyledText> renderRow(const Layout& layout, const Row& row) const;

    /// @brief Each slot's cell broken into the lines it takes in its column; @p shown is null where the row has no cell.
    std::vector<std::vector<StyledText>> wrapCells(const Layout& layout, std::span<const StyledText* const> shown) const;

    /// @brief A wrapped row's first line: the prefix gutter, then each slot's first line in its column. Fills @p starts with where each slot begins.
    StyledText firstRowLine(const Layout& layout, const StyledText& rowPrefix, std::span<const StyledText* const> firstLines,
                            std::vector<size_t>& starts) const;

    /// @brief The lines of a wrapped row after its first, each cell's piece in its column.
    void appendContinuationLines(const Layout& layout, const std::vector<std::vector<StyledText>>& cellLines,
                                 const std::vector<size_t>& starts, size_t lineCount, std::vector<StyledText>& rendered) const;

    /// @brief The detail lines under a row.
    void appendDetailLines(const Extra& extra, std::vector<StyledText>& rendered) const;

    /// @brief True when the row is one line: every cell fits its column without a newline and there are no detail lines.
    bool oneLine(const Layout& layout, const Row& row) const;

    /// @brief Writes a row that is one line straight to the builder, with no intermediate texts.
    SHOW_ENGINE void emitOneLine(const Layout& layout, const Row& row);

    /// @brief emitOneLine() for a line that needs no style and no trimming of a suffix: copied straight into the output.
    void writeUnstyledRow(const Layout& layout, const Row& row, size_t shift);

    /// @brief emitOneLine() for any other row: composed in the scratch line, with its style runs.
    void emitStyledRow(const Layout& layout, const Row& row, size_t shift);

    /// @brief Writes @p row in @p layout, as one line when it is one.
    void emitRow(const Layout& layout, const Row& row);

    /// @brief Copies @p content into the pools.
    Stored store(const StyledText& content);

    /// @brief What the rows of a measuring run came to.
    struct Measurement
    {
        std::vector<size_t> widest;     ///< The widest line of each column's cells.
        size_t rows = 0;                ///< How many rows were seen.
        uint32_t column = 0;            ///< The column the next cell of the row being measured is in.
        bool newline = false;           ///< Whether any cell holds a newline.
    };

    /// @brief Notes a cell of @p width characters in the next column of the row being measured.
    void noteWidth(size_t width);

    /// @brief Notes @p text, whose width is @p width when it is one line, as the next cell of the row being measured.
    void noteText(std::string_view text, size_t width);

    /// @brief The text of a stored value.
    std::string_view textOf(const Stored& s) const noexcept { return std::string_view(pool).substr(s.off, s.len); }

    /// @brief The style runs of a stored value, relative to its text.
    std::span<const StyleRun> runsOf(const Stored& s) const noexcept { return std::span<const StyleRun>(runPool).subspan(s.runOff, s.runCount); }

    /// @brief A stored value as a StyledText of its own.
    StyledText materialize(const Stored& s) const;

    /// @brief Measured layout: where each visible column starts in a line and what a full line costs.
    void settle(Layout& layout);

    /// @brief Measures, fits and emits the whole table.
    SHOW_ENGINE void render();

    Builder& out;                       ///< Where flush() writes the rendered table.
    TableSpec layoutSpec;               ///< Table-level gaps, header separator and fit behaviour.
    std::vector<Column> columns;        ///< Declared columns, in declaration order.
    std::vector<Group> groups;          ///< Declared groups, indexed by the id groupBegin() returned.
    std::vector<size_t> openGroups;     ///< Ids of the groups not yet closed, innermost last.
    std::vector<StyledText> rawHeaderLines; ///< Free-form header lines, drawn above the column headers.
    std::vector<Row> rows;              ///< Rows begun so far, measured at flush().
    std::vector<Cell> cells;            ///< Every row's cells, row after row.
    std::vector<CellRuns> cellRuns;     ///< The cells that carry style runs, in cell order.
    std::vector<Extra> extras;          ///< The rows' prefixes, suffixes and detail ranges.
    std::vector<Detail> details;        ///< Every row's detail lines, row after row.
    std::string pool;                   ///< The text of every cell, prefix, suffix and detail.
    std::vector<StyleRun> runPool;      ///< The style runs of everything in @c pool.
    StyledText lineScratch;             ///< The row being written, reused from row to row so a row allocates nothing.
    bool anyNewline = false;            ///< True when any cell holds a newline; set before the layout is measured, and until then no cell needs splitting.
    bool inRow = false;                 ///< Whether a row is open and still accepting entries.
    bool flushed = false;               ///< Whether the table has already been written.
    bool measureOnly = false;           ///< Rows are measured and thrown away (see beginMeasuring()).
    Measurement seen;                   ///< What the measuring run saw; empty for a table that never measured.
    bool streaming = false;             ///< Rows are written as they end (see beginStreaming()).
    bool streamDiscard = false;         ///< Streaming, but nothing is to be written.
    size_t streamedRows = 0;            ///< Rows written so far while streaming.
    std::unique_ptr<Layout> streamLayout; ///< The layout every streamed row is written in.

    /// @brief Writes the row that just ended and forgets it.
    void emitStreamed();
};
}

#endif // SHOW_TABLE_H
