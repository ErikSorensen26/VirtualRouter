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
/// @brief One rendered output line; @c record groups the lines that came from one logical row.
struct Line
{
    std::string text;
    uint32_t record = 0;
    bool raw = false;
    std::vector<StyleRun> styles;
    std::vector<Segment> segments() const;
};

/// @brief Rendering constraints; width is the terminal width tables fit themselves to.
struct Options
{
    size_t width = 80;
};

/// @brief The finished lines of one show, as plain text or as styled segments.
struct Output
{
    std::vector<Line> lines;
    std::string str() const;
    std::vector<Segment> segments() const;
};

/// @brief What sectionBegin saved so sectionEnd can restore the indent and line numbering.
struct SectionState
{
    SectSpec spec;
    size_t mark = 0;
    size_t bodyMark = 0;
    size_t savedIndent = 0;
    size_t linenoNext = 0;
};

/// @brief Line numbering in effect for the lines emitted while it is active.
struct LinenoState
{
    bool active = false;
    size_t width = 0;
    size_t next = 1;
};

/**
 * @brief Collects a show's output line by line, wrapping, indenting and aligning it as it goes.
 * @ingroup SHOW
 *
 * Key/value blocks and tables are held back until they close so their columns can be sized to the widest entry.
 * Not thread-safe; one Builder renders one show.
 */
class Builder
{
public:
    explicit Builder(Options options = {}) : opts(options) {}
    SHOW_ENGINE ~Builder();
    Builder(const Builder&) = delete;
    Builder& operator=(const Builder&) = delete;

    const Options& options() const noexcept { return opts; }
    size_t indent() const noexcept { return indentWidth; }
    size_t avail() const noexcept;

    SHOW_ENGINE void line(Composition content);
    SHOW_ENGINE void prose(Composition content);
    SHOW_ENGINE void blank(size_t count = 1);
    SHOW_ENGINE void separator(std::string_view pattern, Width width);
    SHOW_ENGINE void raw(std::string_view text, bool indented);
    SHOW_ENGINE void kv(std::string_view key, std::string_view separator, Composition value);

    /// @brief Shifts the indent by @p columns (or to it, if @p absolute); returns the prior value for indentPop().
    size_t indentPush(size_t columns, bool absolute) noexcept;
    /// @brief Restores the indent to a value indentPush() returned.
    void indentPop(size_t saved) noexcept { indentWidth = saved; }

    SHOW_ENGINE SectionState sectionBegin(const SectSpec& spec, std::optional<Composition> heading);
    SHOW_ENGINE void sectionEnd(const SectionState& state);

    SHOW_ENGINE void kvBlockBegin(const KvSpec& spec);
    SHOW_ENGINE void kvBlockEnd();

    /// @brief Starts line numbering at @p width columns; returns the prior state for linenoPop().
    SHOW_ENGINE LinenoState linenoPush(size_t width);
    /// @brief Restores line numbering to a state linenoPush() returned.
    SHOW_ENGINE void linenoPop(const LinenoState& saved);

    SHOW_ENGINE void emit(StyledText text, bool isRaw, bool newRecord);
    SHOW_ENGINE void emitRecord(std::vector<StyledText> texts, bool isRaw = false);

    void setLastTableWidth(size_t width) noexcept { tableWidth = width; }
    size_t lastTableWidth() const noexcept { return tableWidth; }

    SHOW_ENGINE Output finish();

private:
    struct PendingLine
    {
        StyledText text;
        bool raw = false;
        bool newRecord = true;
    };

    struct PendingKeyValue
    {
        size_t indent = 0;
        std::string key;
        std::string separator;
        StyledText value;
    };

    using Pending = std::variant<PendingLine, PendingKeyValue>;

    struct KvBlock
    {
        KvSpec spec;
        std::vector<Pending> items;
    };

    SHOW_ENGINE void emitContinued(StyledText text, size_t continuationColumn);
    SHOW_ENGINE void writeKv(const PendingKeyValue& entry, bool sepFirst, size_t keyColumns);
    SHOW_ENGINE static std::vector<std::pair<size_t, size_t>> widestKeys(const KvBlock& block);

    size_t sinkSize() const noexcept;
    void sinkTruncate(size_t size);

    Options opts;
    std::vector<Line> lines;
    std::vector<KvBlock> kvBlocks;
    LinenoState lineno;
    size_t indentWidth = 0;
    size_t tableWidth = 0;
    uint32_t record = 0;
};

/// @brief A legend: a heading followed by code/description pairs, aligned on the widest code; written to the Builder by finish().
class Legend
{
public:
    SHOW_ENGINE Legend(Builder& builder, std::string_view heading, const LegendSpec& spec);
    SHOW_ENGINE ~Legend();
    Legend(const Legend&) = delete;
    Legend& operator=(const Legend&) = delete;

    SHOW_ENGINE void entry(std::string_view code, Composition description);
    SHOW_ENGINE void brk();
    SHOW_ENGINE void finish();

private:
    struct Entry
    {
        std::string code;
        StyledText description;
        bool breakAfter = false;
    };

    StyledText renderEntry(const Entry& entry, size_t codeWidth) const;

    Builder& out;
    std::string title;
    LegendSpec layout;
    std::vector<Entry> entries;
};

/**
 * @brief A table whose column widths are measured from its rows, then shrunk to fit the terminal when it flushes.
 * @ingroup SHOW
 *
 * Columns and column groups are declared first, then rows of cells; nothing is written to the Builder until flush().
 */
class Table
{
public:
    SHOW_ENGINE Table(Builder& builder, const TableSpec& spec);
    SHOW_ENGINE ~Table();
    Table(const Table&) = delete;
    Table& operator=(const Table&) = delete;

    SHOW_ENGINE void column(bool visible, std::string_view header, const ColSpec& spec);
    SHOW_ENGINE size_t groupBegin(bool visible, std::string_view label, Align align = Align::LEFT);
    SHOW_ENGINE void groupEnd(size_t id);
    SHOW_ENGINE void rawHeader(Composition text);

    SHOW_ENGINE void rowBegin();
    SHOW_ENGINE void rowEnd();
    SHOW_ENGINE void cell(Composition content);
    SHOW_ENGINE void cellEmpty();
    SHOW_ENGINE void cellOmit();
    SHOW_ENGINE void prefix(Composition content);
    SHOW_ENGINE void suffix(Composition content);
    SHOW_ENGINE void detailLine(size_t indent, Composition content);

    size_t rowCount() const noexcept { return rows.size(); }
    SHOW_ENGINE void flush();

private:
    enum class CellState : uint8_t { OMITTED, EMPTY, PRESENT };

    struct Column
    {
        ColSpec spec;
        bool visible = true;
        std::vector<std::string> header;
    };

    struct Group
    {
        std::string label;
        Align align = Align::LEFT;
        bool visible = true;
        size_t first = 0;
        size_t last = 0;
        size_t depth = 0;
    };

    struct Cell
    {
        CellState state = CellState::OMITTED;
        StyledText content;
    };

    struct Row
    {
        StyledText prefix;
        StyledText suffix;
        std::vector<Cell> cells;
        std::vector<std::pair<size_t, StyledText>> details;
    };

    struct Layout;

    Row& currentRow();
    SHOW_ENGINE Layout measure() const;
    SHOW_ENGINE void fitToTerminal(Layout& layout) const;
    SHOW_ENGINE std::vector<StyledText> renderHeader(const Layout& layout) const;
    SHOW_ENGINE std::vector<StyledText> renderRow(const Layout& layout, const Row& row) const;
    SHOW_ENGINE void render();

    Builder& out;
    TableSpec layoutSpec;
    std::vector<Column> columns;
    std::vector<Group> groups;
    std::vector<size_t> openGroups;
    std::vector<StyledText> rawHeaderLines;
    std::vector<Row> rows;
    bool inRow = false;
    bool flushed = false;
};
}

#endif // SHOW_ENGINE_H
