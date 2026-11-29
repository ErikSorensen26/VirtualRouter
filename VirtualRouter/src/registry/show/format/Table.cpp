// Table.cpp

#include "registry/show/format/Table.h"

#include <algorithm>
#include <iterator>

#include "registry/show/format/Reserve.hpp"
#include "registry/show/format/TableLayout.h"

namespace show::formatter
{
namespace
{
// The storage of the last big table this thread rendered. Showing is repeated in a long-lived process, and the arrays
// of a table of thousands of rows are large enough that the allocator hands each one back to the system after every
// show, which then has to fault the pages in again for the next; keeping them makes the next show start warm.
constexpr size_t SPARE_LIMIT = 16u << 20; // bytes kept, in all
}

SHOW_ENGINE Table::Table(Builder& builder, const TableSpec& spec) : out(builder), layoutSpec(spec)
{
    Spare& spare = spareStorage();
    rows = std::move(spare.rows);
    cells = std::move(spare.cells);
    pool = std::move(spare.pool);
    runPool = std::move(spare.runPool);
    lineScratch = std::move(spare.lineScratch);
}

SHOW_ENGINE Table::~Table()
{
    Spare& spare = spareStorage();
    rows.clear();
    cells.clear();
    pool.clear();
    runPool.clear();
    lineScratch.clear();
    const size_t bytes = rows.capacity() * sizeof(Row) + cells.capacity() * sizeof(Cell) + pool.capacity() +
                         runPool.capacity() * sizeof(StyleRun) + lineScratch.text().capacity();
    if (bytes > SPARE_LIMIT) return;
    spare.rows = std::move(rows);
    spare.cells = std::move(cells);
    spare.pool = std::move(pool);
    spare.runPool = std::move(runPool);
    spare.lineScratch = std::move(lineScratch);
}

Table::Spare& Table::spareStorage()
{
    static thread_local Spare spare;
    return spare;
}

SHOW_ENGINE void Table::column(bool visible, std::string_view header, const ColSpec& spec)
{
    SHOW_ASSERT(rows.empty() && !inRow, "COL entries must come before rows");
    Column added{spec, visible && std::ranges::all_of(openGroups, [this](size_t id) { return groups[id].visible; }), {}};
    if (!header.empty())
        for (const TextRange& range : lineRanges(header))
            added.header.emplace_back(header.substr(range.begin, range.length));
    columns.push_back(std::move(added));
}

SHOW_ENGINE size_t Table::groupBegin(bool visible, std::string_view label, Align align)
{
    const bool parentVisible = openGroups.empty() || groups[openGroups.back()].visible;
    groups.push_back(Group{std::string(label), align, visible && parentVisible, columns.size(), columns.size(), openGroups.size()});
    openGroups.push_back(groups.size() - 1);
    return groups.size() - 1;
}

SHOW_ENGINE void Table::groupEnd(size_t id)
{
    SHOW_ASSERT(!openGroups.empty() && openGroups.back() == id, "TGROUP_END mismatch");
    openGroups.pop_back();
    groups[id].last = columns.size();
}

SHOW_ENGINE void Table::rawHeader(Composition text)
{
    // A streaming table writes its header when it begins, from the lines its measure-only run collected.
    if (streaming) return;
    std::ranges::move(text.text.splitLines(), std::back_inserter(rawHeaderLines));
}

void Table::reserveRows(size_t count, size_t columnCount, size_t bytesPerRow)
{
    if (measureOnly || streaming) return;
    // The text of a row is estimated from the format, and half as much again is reserved on top: memory that is reserved and not
    // written is never faulted in, so too much costs nothing and too little costs a regrow and a copy.
    const size_t estimate = bytesPerRow ? bytesPerRow : columnCount * 12;
    const size_t bytes = std::min<size_t>(count * estimate + count * estimate / 2, size_t{4} << 30);
    reserveHuge(rows, rows.size() + count);
    reserveHuge(cells, cells.size() + count * columnCount);
    reserveHuge(pool, pool.size() + bytes);
}

SHOW_ENGINE void Table::rowBegin()
{
    if (measureOnly)
    {
        seen.column = 0;
        ++seen.rows;
        inRow = true;
        return;
    }
    Row row;
    row.cellBegin = static_cast<uint32_t>(cells.size());
    rows.push_back(row);
    inRow = true;
}

SHOW_ENGINE void Table::rowEnd()
{
    if (measureOnly)
    {
        inRow = false;
        return;
    }
    SHOW_ASSERT(inRow, "rowEnd without rowBegin");
    SHOW_ASSERT(rows.back().cellCount <= columns.size(), "more CELL entries than COL entries");
    inRow = false;
    if (streaming) emitStreamed();
}

void Table::emitStreamed()
{
    ++streamedRows;
    if (!streamDiscard)
    {
        emitRow(*streamLayout, rows.back());
        if ((streamedRows & 63) == 0) out.flushFinished();
    }
    rows.clear();
    cells.clear();
    cellRuns.clear();
    extras.clear();
    details.clear();
    pool.clear();
    runPool.clear();
}

Table::Row& Table::currentRow()
{
    SHOW_ASSERT(inRow, "a row entry outside ROWS_BEGIN/ROW_BEGIN");
    return rows.back();
}

const Table::Extra& Table::extraOf(const Row& row) const noexcept
{
    static const Extra none;
    return row.extra == NO_EXTRA ? none : extras[row.extra];
}

Table::Extra& Table::extraFor(Row& row)
{
    if (row.extra == NO_EXTRA)
    {
        row.extra = static_cast<uint32_t>(extras.size());
        extras.emplace_back();
        extras.back().detailBegin = static_cast<uint32_t>(details.size());
    }
    return extras[row.extra];
}

Table::Stored Table::store(const StyledText& content)
{
    Stored at;
    at.off = static_cast<uint32_t>(pool.size());
    at.len = static_cast<uint32_t>(content.width());
    pool.append(content.text());
    if (!content.runs().empty())
    {
        at.runOff = static_cast<uint32_t>(runPool.size());
        at.runCount = static_cast<uint32_t>(content.runs().size());
        runPool.insert(runPool.end(), content.runs().begin(), content.runs().end());
    }
    return at;
}

Table::Stored Table::storedCell(uint32_t index) const
{
    Stored s;
    s.off = cells[index].off;
    s.len = cells[index].len;
    if (!cellRuns.empty())
    {
        const auto it = std::ranges::lower_bound(cellRuns, index, {}, &CellRuns::cell);
        if (it != cellRuns.end() && it->cell == index)
        {
            s.runOff = it->runOff;
            s.runCount = it->runCount;
        }
    }
    return s;
}

StyledText Table::materialize(const Stored& s) const
{
    StyledText text;
    text.append(textOf(s), runsOf(s));
    return text;
}

void Table::noteWidth(size_t width)
{
    if (seen.column >= seen.widest.size()) seen.widest.resize(seen.column + 1, 0);
    if (width > seen.widest[seen.column]) seen.widest[seen.column] = width;
    ++seen.column;
}

void Table::noteText(std::string_view text, size_t width)
{
    if (text.find('\n') == std::string_view::npos)
    {
        noteWidth(width);
        return;
    }
    seen.newline = true;
    size_t widest = 0;
    for (const TextRange range : lineRanges(text)) widest = std::max(widest, range.length);
    noteWidth(widest);
}

void Table::mergeMeasured(const std::vector<size_t>& widest, size_t count)
{
    if (seen.widest.size() < widest.size()) seen.widest.resize(widest.size(), 0);
    for (size_t at = 0; at < widest.size(); ++at) seen.widest[at] = std::max(seen.widest[at], widest[at]);
    seen.rows += count;
}

SHOW_ENGINE void Table::cell(const StyledText& content)
{
    if (measureOnly)
    {
        noteText(content.text(), content.width());
        return;
    }
    Row& row = currentRow();
    const Stored at = store(content);
    if (at.runCount != 0) cellRuns.push_back(CellRuns{static_cast<uint32_t>(cells.size()), at.runOff, at.runCount});
    cells.push_back(Cell{at.off, at.len});
    ++row.cellCount;
}

SHOW_ENGINE void Table::commitStaged(size_t from)
{
    if (measureOnly)
    {
        const std::string_view text = std::string_view(pool).substr(from);
        noteText(text, text.size());
        pool.resize(from);
        return;
    }
    Row& row = currentRow();
    cells.push_back(Cell{static_cast<uint32_t>(from), static_cast<uint32_t>(pool.size() - from)});
    ++row.cellCount;
}

SHOW_ENGINE void Table::cellEmpty()
{
    if (measureOnly)
    {
        ++seen.column;
        return;
    }
    Row& row = currentRow();
    cells.push_back(Cell{});
    ++row.cellCount;
}

SHOW_ENGINE void Table::cellOmit()
{
    cellEmpty();
}

SHOW_ENGINE void Table::prefix(Composition content)
{
    if (measureOnly) return;
    Row& row = currentRow();
    const Stored at = store(content.text);
    extraFor(row).prefix = at;
}

SHOW_ENGINE void Table::suffix(Composition content)
{
    if (measureOnly) return;
    Row& row = currentRow();
    const Stored at = store(content.text);
    extraFor(row).suffix = at;
}

SHOW_ENGINE void Table::detailLine(size_t indent, Composition content)
{
    if (measureOnly) return;
    Row& row = currentRow();
    Extra& extra = extraFor(row);
    details.push_back(Detail{indent, store(content.text)});
    ++extra.detailCount;
}

SHOW_ENGINE void Table::flush()
{
    if (flushed) return;
    flushed = true;
    if (inRow) rowEnd();
    if (streaming)
    {
        out.flushFinished();
        return;
    }
    render();
}

SHOW_ENGINE bool Table::beginStreaming()
{
    measureOnly = false;
    streaming = true;
    streamedRows = 0;

    // What render() decides before it measures anything.
    if (std::ranges::none_of(columns, &Column::visible) || (seen.rows == 0 && !layoutSpec.headerIfEmpty))
    {
        streamDiscard = true;
        return false;
    }

    anyNewline = seen.newline;
    Layout layout = measure();
    fitToTerminal(layout);
    settle(layout);
    layout.fits = false;   // each row is asked whether it is one line, which is the answer `fits` only saves asking

    std::vector<StyledText> header = renderHeader(layout);
    if (!header.empty()) out.emitRecord(std::move(header));
    streamLayout = std::make_unique<Layout>(std::move(layout));
    streamDiscard = false;
    return true;
}
}
