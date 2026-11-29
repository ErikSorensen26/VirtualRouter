// TableLayout.cpp

#include "registry/show/format/TableLayout.h"

#include <algorithm>

namespace show::formatter
{
namespace
{
// The width of a column: its fixed width, else its widest content held within the spec's bounds.
size_t columnWidth(const ColSpec& spec, size_t headerWidth, size_t dataWidth)
{
    if (spec.fixedWidth) return *spec.fixedWidth;
    const size_t width = std::max<size_t>({spec.minWidth, spec.countHeader ? headerWidth : 0, dataWidth});
    if (spec.maxWidth && width > *spec.maxWidth) return std::max<size_t>(*spec.maxWidth, spec.minWidth);
    return width;
}
}

void Table::settle(Layout& layout)
{
    size_t position = layout.prefixWidth;
    layout.starts.resize(layout.visible.size());
    for (size_t slot = 0; slot < layout.visible.size(); ++slot)
    {
        layout.starts[slot] = position;
        position += layout.widths[slot] + layout.gaps[slot];
    }
    out.setLastTableWidth(position);

    layout.slots.clear();
    size_t start = out.indent() + layout.prefixWidth;
    for (size_t slot = 0; slot < layout.visible.size(); ++slot)
    {
        const size_t index = layout.visible[slot];
        layout.slots.push_back({static_cast<uint32_t>(index), start, layout.widths[slot], columns[index].spec.cellAlign});
        start += layout.widths[slot] + layout.gaps[slot];
    }
    layout.lineWidth = out.indent() + position;
}

std::vector<size_t> Table::widestCells() const
{
    // Found in one pass over the cells.
    std::vector<size_t> widest(columns.size(), 0);
    for (const Row& row : rows)
    {
        for (uint32_t at = 0; at < row.cellCount; ++at)
        {
            const Cell& c = cells[row.cellBegin + at];
            if (!c.present()) continue;
            size_t& column = widest[at];
            if (!anyNewline) column = std::max<size_t>(column, c.len);
            else
                for (const TextRange range : lineRanges(std::string_view(pool).substr(c.off, c.len))) column = std::max(column, range.length);
        }
    }

    // A streaming table holds no rows when it is laid out: what its measuring run saw stands for them.
    for (size_t c = 0; c < seen.widest.size() && c < widest.size(); ++c) widest[c] = std::max(widest[c], seen.widest[c]);
    return widest;
}

SHOW_ENGINE Table::Layout Table::measure() const
{
    Layout layout;
    layout.prefixWidth = layoutSpec.prefixWidth;
    layout.headerOverPrefix = layoutSpec.headerOverPrefixOn;
    for (size_t index = 0; index < columns.size(); ++index)
        if (columns[index].visible) layout.visible.push_back(index);

    const size_t slots = layout.visible.size();
    layout.widths.assign(slots, 0);
    layout.gaps.assign(slots, 0);
    layout.headerWidths.assign(slots, 0);
    layout.dataWidths.assign(slots, 0);

    const std::vector<size_t> dataWidths = widestCells();
    for (size_t slot = 0; slot < slots; ++slot)
    {
        const size_t index = layout.visible[slot];
        const Column& col = columns[index];
        for (const std::string& header : col.header) layout.headerWidths[slot] = std::max(layout.headerWidths[slot], header.size());

        layout.dataWidths[slot] = dataWidths[index];
        layout.widths[slot] = columnWidth(col.spec, layout.headerWidths[slot], dataWidths[index]);
        if (slot + 1 < slots) layout.gaps[slot] = col.spec.gapWidth.value_or(layoutSpec.gapWidth);
    }

    spanGroups(layout);
    return layout;
}

void Table::spanGroups(Layout& layout) const
{
    const size_t slots = layout.visible.size();
    layout.groupSpans.resize(groups.size());
    for (size_t id = 0; id < groups.size(); ++id)
    {
        const Group& group = groups[id];
        if (!group.visible) continue;
        std::optional<std::pair<size_t, size_t>> span;
        for(size_t slot = 0; slot < slots; ++slot)
        {
            if (layout.visible[slot] < group.first || layout.visible[slot] >= group.last) continue;
            if (!span) span.emplace(slot, slot);
            span->second = slot;
        }
        if (!span) continue;

        const auto [firstSlot, lastSlot] = *span;
        size_t spanned = layout.headerOverPrefix && firstSlot == 0 ? layout.prefixWidth : 0;
        for (size_t slot = firstSlot; slot <= lastSlot; ++slot)
            spanned += layout.widths[slot] + (slot < lastSlot? layout.gaps[slot] : 0);
        if (group.label.size() > spanned) layout.widths[lastSlot] += group.label.size() - spanned;
        layout.groupSpans[id] = span;
    }
}

SHOW_ENGINE void Table::fitToTerminal(Layout& layout) const
{
    const size_t available = out.avail();
    if (!layoutSpec.fitOn || available == 0) return;

    for (size_t total = layout.totalWidth(); total > available; --total)
    {
        std::optional<size_t> widest;
        for(size_t slot = 0; slot < layout.visible.size(); ++slot)
        {
            const ColSpec& spec = columns[layout.visible[slot]].spec;
            if (spec.overflow == Overflow::SPILL || spec.fixedWidth) continue;
            const size_t floor = std::max<size_t>({spec.minWidth, spec.countHeader ? layout.headerWidths[slot] : 0, size_t{1}});
            if (layout.widths[slot] <= floor) continue;
            if (!widest || layout.widths[slot] > layout.widths[*widest]) widest = slot;
        }
        if (!widest) return;
        --layout.widths[*widest];
    }
}

SHOW_ENGINE std::vector<StyledText> Table::renderHeader(const Layout& layout) const
{
    const size_t indent = out.indent();
    std::vector<StyledText> header;
    for (const StyledText& rawLine : rawHeaderLines) header.push_back(withIndent(indent, rawLine));
    if (!layoutSpec.showHeader) return header;

    appendGroupLines(layout, header);
    appendTitleLines(layout, header);
    if (layoutSpec.sepOn) header.push_back(headerRule(layout));
    return header;
}

void Table::appendGroupLines(const Layout& layout, std::vector<StyledText>& header) const
{
    const size_t indent = out.indent();
    std::optional<size_t> deepest;
    for(size_t id = 0; id < groups.size(); ++id)
        if (layout.groupSpans[id])
            deepest = std::max(deepest.value_or(0), groups[id].depth);

    for (size_t depth = 0; deepest && depth <= *deepest; ++depth)
    {
        StyledText line = StyledText::spaces(indent);
        size_t cursor = 0;
        bool wrote = false;
        for (size_t id = 0; id < groups.size(); ++id)
        {
            if (!layout.groupSpans[id] || groups[id].depth != depth) continue;
            const auto [firstSlot, lastSlot] = *layout.groupSpans[id];
            const size_t begin = layout.headerStart(firstSlot);
            const size_t end = layout.starts[lastSlot] + layout.widths[lastSlot];
            advanceTo(line, cursor, begin);
            cursor += line.appendAligned(StyledText(groups[id].label), end - begin, groups[id].align);
            wrote = true;
        }
        if (wrote) header.push_back(std::move(line));
    }
}

void Table::appendTitleLines(const Layout& layout, std::vector<StyledText>& header) const
{
    const size_t indent = out.indent();
    const size_t slots = layout.visible.size();
    size_t headerLines = 0;
    for (const size_t index : layout.visible)
        headerLines = std::max(headerLines, columns[index].header.size());
    for (size_t row = 0; row < headerLines; ++row)
    {
        StyledText line = StyledText::spaces(indent);
        size_t cursor = 0;
        for (size_t slot = 0; slot < slots; ++slot)
        {
            const Column& col = columns[layout.visible[slot]];
            const size_t lineCount = col.header.size();
            const size_t skipped = col.spec.headVAlign == VAlign::BOTTOM ? headerLines - lineCount : 0;
            if (row < skipped || row - skipped >= lineCount || col.header[row - skipped].empty()) continue;
            advanceTo(line, cursor, layout.headerStart(slot));
            cursor += line.appendAligned(StyledText(col.header[row - skipped]), layout.headerWidth(slot),
                                         col.spec.headAlign.value_or(col.spec.cellAlign));
        }
        header.push_back(std::move(line));
    }
}

StyledText Table::headerRule(const Layout& layout) const
{
    const size_t slots = layout.visible.size();
    StyledText rule = StyledText::spaces(out.indent() + (layout.headerOverPrefix ? 0 : layout.prefixWidth));
    for (size_t slot = 0; slot < slots; ++slot)
    {
        rule.append(layout.headerWidth(slot), layoutSpec.sepFill);
        if (slot + 1 == slots) continue;
        rule.append(layoutSpec.sepJoint);
        if (layout.gaps[slot] > layoutSpec.sepJoint.size())
            rule.append(layout.gaps[slot] - layoutSpec.sepJoint.size(), layoutSpec.sepGapFill);
    }
    return rule;
}
}
