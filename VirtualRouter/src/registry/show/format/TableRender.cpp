// TableRender.cpp

#include "registry/show/format/TableLayout.h"

#include <algorithm>
#include <cstring>

namespace show::formatter
{
namespace
{
std::vector<StyledText> fitCell(const StyledText& content, size_t width, Overflow overflow)
{
    std::vector<StyledText> fitted;
    for (const StyledText& line : content.splitLines())
    {
        if (overflow == Overflow::SPILL || line.width() <= width)
        {
            fitted.push_back(line);
        }
        else if (overflow == Overflow::WRAP)
        {
            for (const TextRange& piece : wordWrap(line.text(), width, width, true))
                fitted.push_back(line.slice(piece.begin, piece.length));
        }
        else if (overflow == Overflow::ELLIPSIS && width > 3)
        {
            StyledText shortened = line.slice(0, width - 3);
            shortened.append("...");
            fitted.push_back(std::move(shortened));
        }
        else
        {
            fitted.push_back(line.slice(0, width));
        }
    }
    return fitted;
}
}

SHOW_ENGINE void Table::render()
{
    if (std::ranges::none_of(columns, &Column::visible)) return;
    if (rows.empty() && !layoutSpec.headerIfEmpty) return;

    // Whether anything holds a newline is asked once, of the whole pool, and not of every cell as it is stored.
    anyNewline = pool.find('\n') != std::string::npos;

    Layout layout = measure();
    fitToTerminal(layout);
    settle(layout);

    // When no column was narrowed below its widest cell, no row needs checking: every one is a single line.
    layout.fits = !anyNewline && details.empty();
    for (size_t slot = 0; layout.fits && slot < layout.visible.size(); ++slot)
        layout.fits = layout.dataWidths[slot] <= layout.widths[slot];

    std::vector<StyledText> header = renderHeader(layout);
    out.reserve(rows.size() + header.size(), (rows.size() + header.size()) * (out.indent() + layout.totalWidth() + 1));
    if (!header.empty()) out.emitRecord(std::move(header));
    for (const Row& row : rows) emitRow(layout, row);
}

void Table::emitRow(const Layout& layout, const Row& row)
{
    if (layout.fits || oneLine(layout, row)) emitOneLine(layout, row);
    else out.emitRecord(renderRow(layout, row));
}

// ---- rows that wrap, split or carry details ----

SHOW_ENGINE std::vector<StyledText> Table::renderRow(const Layout& layout, const Row& row) const
{
    static const StyledText nothing;
    const size_t slots = layout.visible.size();

    // This path is for rows that wrap, split or carry details, so their cells are put back into texts here.
    std::vector<StyledText> texts(row.cellCount);
    for (uint32_t at = 0; at < row.cellCount; ++at)
        if (cells[row.cellBegin + at].present()) texts[at] = materialize(storedCell(row.cellBegin + at));
    const Extra& extra = extraOf(row);
    const StyledText rowSuffix = materialize(extra.suffix);

    std::vector<const StyledText*> shown(slots, nullptr); // each slot's cell, null where the row has none
    for (size_t slot = 0; slot < slots; ++slot)
    {
        const size_t index = layout.visible[slot];
        if (index < row.cellCount && cells[row.cellBegin + index].present()) shown[slot] = &texts[index];
    }

    // A row here only for its details has cells that fit as they are; otherwise each is broken into the lines it takes.
    bool allFit = true;
    for (size_t slot = 0; allFit && slot < slots; ++slot)
        if (shown[slot])
            allFit = shown[slot]->width() <= layout.widths[slot] && shown[slot]->text().find('\n') == std::string::npos;

    std::vector<std::vector<StyledText>> cellLines;
    if (!allFit) cellLines = wrapCells(layout, shown);
    size_t lineCount = 1;
    for (const std::vector<StyledText>& lines : cellLines) lineCount = std::max(lineCount, lines.size());

    std::vector<const StyledText*> firstLines(slots, &nothing);
    for (size_t slot = 0; slot < slots; ++slot)
    {
        if (!allFit)
        {
            if (!cellLines[slot].empty()) firstLines[slot] = &cellLines[slot].front();
        }
        else if (shown[slot]) firstLines[slot] = shown[slot];
    }

    std::vector<size_t> starts(slots);
    StyledText first = firstRowLine(layout, materialize(extra.prefix), firstLines, starts);
    first.rstrip();
    if (!rowSuffix.empty())
    {
        first.append(layoutSpec.suffixGapWidth, ' ');
        first.append(rowSuffix);
    }

    std::vector<StyledText> rendered;
    rendered.push_back(std::move(first));
    appendContinuationLines(layout, cellLines, starts, lineCount, rendered);
    appendDetailLines(extra, rendered);
    return rendered;
}

std::vector<std::vector<StyledText>> Table::wrapCells(const Layout& layout, std::span<const StyledText* const> shown) const
{
    std::vector<std::vector<StyledText>> cellLines(shown.size());
    for (size_t slot = 0; slot < shown.size(); ++slot)
        if (shown[slot])
            cellLines[slot] = fitCell(*shown[slot], layout.widths[slot], columns[layout.visible[slot]].spec.overflow);
    return cellLines;
}

StyledText Table::firstRowLine(const Layout& layout, const StyledText& rowPrefix, std::span<const StyledText* const> firstLines,
                               std::vector<size_t>& starts) const
{
    const size_t indent = out.indent();
    const size_t slots = layout.visible.size();

    StyledText first = StyledText::spaces(indent);
    size_t cursor = 0;
    if (layout.prefixWidth > 0 || !rowPrefix.empty())
    {
        first.append(rowPrefix);
        cursor = std::max(rowPrefix.width(), layout.prefixWidth);
        first.padTo(indent + cursor);
    }
    for (size_t slot = 0; slot < slots; ++slot)
    {
        starts[slot] = cursor;
        cursor += first.appendAligned(*firstLines[slot], layout.widths[slot], columns[layout.visible[slot]].spec.cellAlign);
        if (slot + 1 == slots) continue;
        first.append(layout.gaps[slot], ' ');
        cursor += layout.gaps[slot];
    }
    return first;
}

void Table::appendContinuationLines(const Layout& layout, const std::vector<std::vector<StyledText>>& cellLines,
                                    const std::vector<size_t>& starts, size_t lineCount, std::vector<StyledText>& rendered) const
{
    for (size_t lineIndex = 1; lineIndex < lineCount; ++lineIndex)
    {
        StyledText line = StyledText::spaces(out.indent());
        size_t lineCursor = 0;
        for (size_t slot = 0; slot < layout.visible.size(); ++slot)
        {
            if (cellLines[slot].size() <= lineIndex) continue;
            const ColSpec& spec = columns[layout.visible[slot]].spec;
            advanceTo(line, lineCursor, starts[slot] + spec.contIndent);
            const size_t width = layout.widths[slot] > spec.contIndent ? layout.widths[slot] - spec.contIndent : 0;
            lineCursor += line.appendAligned(cellLines[slot][lineIndex], width, spec.cellAlign);
        }
        rendered.push_back(std::move(line));
    }
}

void Table::appendDetailLines(const Extra& extra, std::vector<StyledText>& rendered) const
{
    for (uint32_t at = 0; at < extra.detailCount; ++at)
    {
        const Detail& detail = details[extra.detailBegin + at];
        for (const StyledText& detailLine : materialize(detail.at).splitLines())
            rendered.push_back(withIndent(out.indent() + detail.indent, detailLine));
    }
}

// ---- rows that are one line ----

bool Table::oneLine(const Layout& layout, const Row& row) const
{
    if (extraOf(row).detailCount != 0) return false;
    for (size_t slot = 0; slot < layout.visible.size(); ++slot)
    {
        const size_t index = layout.visible[slot];
        if (index >= row.cellCount) continue;
        const Cell& c = cells[row.cellBegin + index];
        if (!c.present()) continue;
        if (c.len > layout.widths[slot]) return false;
        if (anyNewline && std::string_view(pool).substr(c.off, c.len).find('\n') != std::string_view::npos) return false;
    }
    return true;
}

SHOW_ENGINE void Table::emitOneLine(const Layout& layout, const Row& row)
{
    const Extra& extra = extraOf(row);

    // A row whose prefix is wider than the gutter shifts every field; every other row has the line the layout worked out once.
    const size_t shift = std::max(layout.prefixWidth, static_cast<size_t>(extra.prefix.len)) - layout.prefixWidth;

    // With no style anywhere in the table and nothing after the cells, the line goes straight into the output.
    if (out.direct() && cellRuns.empty() && extra.prefix.runCount == 0 && extra.suffix.len == 0)
        writeUnstyledRow(layout, row, shift);
    else
        emitStyledRow(layout, row, shift);
}

void Table::writeUnstyledRow(const Layout& layout, const Row& row, size_t shift)
{
    const size_t indent = out.indent();
    const Extra& extra = extraOf(row);
    const size_t total = layout.lineWidth + shift;

    out.writeLine(total, [&](char* base) {
        std::memset(base, ' ', total);
        if (extra.prefix.len != 0) std::memcpy(base + indent, pool.data() + extra.prefix.off, extra.prefix.len);
        for (const Layout::Slot& slot : layout.slots)
        {
            if (slot.index >= row.cellCount) continue;
            const Cell& c = cells[row.cellBegin + slot.index];
            if (c.present()) std::memcpy(base + slot.start + shift + alignOffset(c.len, slot.width, slot.align), pool.data() + c.off, c.len);
        }
    });
}

void Table::emitStyledRow(const Layout& layout, const Row& row, size_t shift)
{
    const size_t indent = out.indent();
    const size_t slots = layout.visible.size();
    const Extra& extra = extraOf(row);

    StyledText& first = lineScratch;
    first.clear();
    std::string& line = first.buffer();
    line.assign(layout.lineWidth + shift, ' ');
    char* base = line.data();

    // Cell by cell, a field is spaces already; only the cell's own bytes are copied in, and its style runs shifted to where they landed.
    const auto put = [&](size_t at, const Stored& stored)
    {
        std::memcpy(base + at, pool.data() + stored.off, stored.len);
        for (const StyleRun& run : runsOf(stored)) first.addRun({run.begin + at, run.end + at, run.style});
    };

    size_t at = indent;
    if (layout.prefixWidth > 0 || extra.prefix.len != 0)
    {
        put(at, extra.prefix);
        at = indent + layout.prefixWidth + shift;
    }
    for (size_t slot = 0; slot < slots; ++slot)
    {
        const size_t index = layout.visible[slot];
        const size_t width = layout.widths[slot];
        if (index < row.cellCount && cells[row.cellBegin + index].present())
        {
            const Cell& c = cells[row.cellBegin + index];
            const size_t where = at + alignOffset(c.len, width, columns[index].spec.cellAlign);
            std::memcpy(base + where, pool.data() + c.off, c.len);
            if (!cellRuns.empty())
                for (const StyleRun& run : runsOf(storedCell(row.cellBegin + static_cast<uint32_t>(index)))) first.addRun({run.begin + where, run.end + where, run.style});
        }
        at += width;
        if (slot + 1 < slots) at += layout.gaps[slot];
    }

    first.rstrip();
    if (extra.suffix.len != 0)
    {
        first.append(layoutSpec.suffixGapWidth, ' ');
        first.append(textOf(extra.suffix), runsOf(extra.suffix));
    }
    out.emit(first, false, true);
}
}
