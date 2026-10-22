// ShowEngine.cpp

#include <algorithm>
#include <utility>

#include "ShowEngine.h"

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

std::vector<Segment> Line::segments() const
{
    const std::string_view whole(text);
    std::vector<Segment> result;
    const auto push = [&](size_t begin, size_t end, const cli::Style& style)
    {
        if (begin == end) return;
        if (!result.empty() && result.back().style == style)
        {
            const size_t start = static_cast<size_t>(result.back().text.data() - whole.data());
            result.back().text = whole.substr(start, end - start);
            return;
        }
        result.push_back({whole.substr(begin, end - begin), style});
    };

    size_t cursor = 0;
    for (const StyleRun& run : styles)
    {
        push(cursor, run.begin, cli::Style{});
        push(run.begin, run.end, run.style);
        cursor = run.end;
    }
    push(cursor, whole.size(), cli::Style{});

    if (result.empty()) result.push_back({whole, cli::Style{}});
    return result;
}

std::string Output::str() const
{
    std::string text;
    for (const Line& line : lines)
    {
        text.append(line.text);
        text.push_back('\n');
    }
    return text;
}

std::vector<Segment> Output::segments() const
{
    std::vector<Segment> result;
    for (const Line& line : lines)
    {
        std::ranges::copy(line.segments(), std::back_inserter(result));
        result.push_back({"\n", cli::Style{}});
    }
    return result;
}

size_t Builder::avail() const noexcept
{
    if (opts.width == 0) return 0;
    return opts.width > indentWidth ? opts.width - indentWidth : 1;
}

SHOW_ENGINE void Builder::line(Composition content)
{
    emitContinued(withIndent(indentWidth, content.text), indentWidth + content.hang.value_or(0));
}

SHOW_ENGINE void Builder::prose(Composition content)
{
    const size_t hang = content.hang.value_or(0);
    const size_t available = avail();
    const size_t restWidth = available == 0 ? 0 : (available > hang ? available - hang : 1);

    std::vector<StyledText> wrapped;
    const std::string& text = content.text.text();
    for (const TextRange paragraph : lineRanges(text))
    {
        const std::string_view paragraphText = std::string_view(text).substr(paragraph.begin, paragraph.length);
        const size_t firstWidth = wrapped.empty() ? available : restWidth;
        for (const TextRange piece : wordWrap(paragraphText, firstWidth, restWidth, false))
        {
            const size_t indent = indentWidth + (wrapped.empty() ? 0 : hang);
            wrapped.push_back(withIndent(indent, content.text.slice(paragraph.begin + piece.begin, piece.length)));
        }
    }
    emitRecord(std::move(wrapped));
}

SHOW_ENGINE void Builder::blank(size_t count)
{
    for (size_t index = 0; index < count; ++index) emit(StyledText{}, false, true);
}

SHOW_ENGINE void Builder::separator(std::string_view pattern, Width width)
{
    size_t columns = width.columns;
    if (width.kind == Width::Kind::TERMINAL) columns = opts.width ? avail() : tableWidth;
    else if (width.kind == Width::Kind::TABLE) columns = tableWidth;
    if (columns == 0) columns = pattern.size();
    emit(withIndent(indentWidth, StyledText(repeatToWidth(pattern, columns))), false, true);
}

SHOW_ENGINE void Builder::raw(std::string_view text, bool indented)
{
    if (text.ends_with('\n')) text.remove_suffix(1);
    std::vector<StyledText> rawLines;
    for (const TextRange range : lineRanges(text))
        rawLines.push_back(withIndent(indented ? indentWidth : 0, StyledText(text.substr(range.begin, range.length))));
    emitRecord(std::move(rawLines), true);
}

SHOW_ENGINE void Builder::kv(std::string_view key, std::string_view separator, Composition value)
{
    PendingKeyValue entry{indentWidth, std::string(key), std::string(separator), std::move(value.text)};
    if (kvBlocks.empty()) writeKv(entry, false, 0);
    else kvBlocks.back().items.emplace_back(std::move(entry));
}

size_t Builder::indentPush(size_t columns, bool absolute) noexcept
{
    const size_t saved = indentWidth;
    indentWidth = absolute ? columns : indentWidth + columns;
    return saved;
}

SHOW_ENGINE SectionState Builder::sectionBegin(const SectSpec& spec, std::optional<Composition> heading)
{
    SectionState state;
    state.spec = spec;
    state.linenoNext = lineno.next;
    state.mark = sinkSize();
    if (spec.blankBeforeOn) blank();
    if (heading) line(std::move(*heading));
    state.savedIndent = indentWidth;
    indentWidth += spec.indentWidth;
    state.bodyMark = sinkSize();
    return state;
}

SHOW_ENGINE void Builder::sectionEnd(const SectionState& state)
{
    indentWidth = state.savedIndent;
    if (sinkSize() == state.bodyMark)
    {
        switch (state.spec.emptyMode)
        {
            case OnEmpty::DROP:
                sinkTruncate(state.mark);
                lineno.next = state.linenoNext;
                return;
            case OnEmpty::MESSAGE:
                emit(withIndent(indentWidth + state.spec.indentWidth, StyledText(state.spec.emptyMessage)), false, true);
                break;
            case OnEmpty::KEEP:
                break;
        }
    }
    if (state.spec.blankAfterOn) blank();
}

SHOW_ENGINE void Builder::kvBlockBegin(const KvSpec& spec)
{
    kvBlocks.push_back(KvBlock{spec, {}});
}

SHOW_ENGINE std::vector<std::pair<size_t, size_t>> Builder::widestKeys(const KvBlock& block)
{
    std::vector<std::pair<size_t, size_t>> widest;
    for (const Pending& item : block.items)
    {
        const auto* entry = std::get_if<PendingKeyValue>(&item);
        if (entry == nullptr || entry->value.empty()) continue;
        const size_t keyWidth = entry->key.size() + (block.spec.sepFirstOn ? entry->separator.size() : 0);
        const auto level = std::ranges::find(widest, entry->indent, &std::pair<size_t, size_t>::first);
        if (level == widest.end()) widest.emplace_back(entry->indent, keyWidth);
        else level->second = std::max(level->second, keyWidth);
    }
    return widest;
}

SHOW_ENGINE void Builder::kvBlockEnd()
{
    SHOW_ASSERT(!kvBlocks.empty(), "KV_BLOCK_END without KV_BLOCK_BEGIN");
    const KvBlock block = std::move(kvBlocks.back());
    kvBlocks.pop_back();

    const KvSpec& spec = block.spec;
    const std::vector<std::pair<size_t, size_t>> widest = widestKeys(block);
    for (const Pending& item : block.items)
    {
        if (const auto* pendingLine = std::get_if<PendingLine>(&item))
        {
            emit(pendingLine->text, pendingLine->raw, pendingLine->newRecord);
            continue;
        }

        const auto& entry = std::get<PendingKeyValue>(item);
        size_t keyColumns = 0;
        if (spec.valueColumn > 0 && spec.sepFirstOn)
        {
            keyColumns = spec.valueColumn;
        }
        else if (spec.valueColumn > 0)
        {
            keyColumns = spec.valueColumn > entry.separator.size() ? spec.valueColumn - entry.separator.size() : 0;
        }
        else
        {
            const auto level = std::ranges::find(widest, entry.indent, &std::pair<size_t, size_t>::first);
            keyColumns = (level == widest.end() ? 0 : level->second) + spec.gapWidth;
        }
        writeKv(entry, spec.sepFirstOn, std::max<size_t>(keyColumns, spec.keyMinWidth));
    }
}

SHOW_ENGINE LinenoState Builder::linenoPush(size_t width)
{
    SHOW_ASSERT(kvBlocks.empty(), "LINENO_BEGIN inside a KV_BLOCK is not supported");
    const LinenoState saved = lineno;
    if (width == 0) lineno.active = false;
    else lineno = LinenoState{true, width, lineno.active ? lineno.next : 1};
    return saved;
}

SHOW_ENGINE void Builder::linenoPop(const LinenoState& saved)
{
    const size_t next = lineno.next;
    lineno = saved;
    if (lineno.active) lineno.next = next;
}

SHOW_ENGINE void Builder::emit(StyledText text, bool isRaw, bool newRecord)
{
    if (!isRaw) text.rstrip();
    if (!kvBlocks.empty())
    {
        kvBlocks.back().items.emplace_back(PendingLine{std::move(text), isRaw, newRecord});
        return;
    }
    if (lineno.active)
    {
        std::string number;
        appendNumber(number, lineno.next++);
        StyledText numbered = StyledText::spaces(lineno.width > number.size() ? lineno.width - number.size() : 0);
        numbered.append(number);
        numbered.append(1, ' ');
        numbered.append(text);
        text = std::move(numbered);
        if (!isRaw) text.rstrip();
    }
    if (newRecord || lines.empty()) ++record;
    lines.push_back(Line{text.releaseText(), record, isRaw, text.releaseRuns()});
}

SHOW_ENGINE void Builder::emitRecord(std::vector<StyledText> texts, bool isRaw)
{
    bool first = true;
    for (StyledText& text : texts)
    {
        emit(std::move(text), isRaw, first);
        first = false;
    }
}

StyledText::~StyledText() = default;

SHOW_ENGINE Builder::~Builder() = default;

SHOW_ENGINE Output Builder::finish()
{
    SHOW_ASSERT(kvBlocks.empty(), "unterminated KV_BLOCK");
    return Output{std::exchange(lines, {})};
}

SHOW_ENGINE void Builder::emitContinued(StyledText text, size_t continuationColumn)
{
    std::vector<StyledText> parts = text.splitLines();
    for (size_t index = 1; index < parts.size(); ++index) parts[index] = withIndent(continuationColumn, parts[index]);
    emitRecord(std::move(parts));
}

SHOW_ENGINE void Builder::writeKv(const PendingKeyValue& entry, bool sepFirst, size_t keyColumns)
{
    StyledText head = StyledText::spaces(entry.indent);
    head.append(entry.key);
    if (entry.value.empty())
    {
        head.append(trimRight(entry.separator));
        emit(std::move(head), false, true);
        return;
    }
    if (sepFirst)
    {
        head.append(entry.separator);
        head.padTo(entry.indent + keyColumns);
    }
    else
    {
        head.padTo(entry.indent + keyColumns);
        head.append(entry.separator);
    }
    const size_t valueColumn = head.width();
    head.append(entry.value);
    emitContinued(std::move(head), valueColumn);
}

size_t Builder::sinkSize() const noexcept
{
    return kvBlocks.empty() ? lines.size() : kvBlocks.back().items.size();
}

void Builder::sinkTruncate(size_t size)
{
    if (kvBlocks.empty()) lines.resize(size);
    else kvBlocks.back().items.resize(size);
}

SHOW_ENGINE Legend::~Legend() = default;

SHOW_ENGINE Legend::Legend(Builder& builder, std::string_view heading, const LegendSpec& spec)
    : out(builder), title(heading), layout(spec)
{}

SHOW_ENGINE void Legend::entry(std::string_view code, Composition description)
{
    entries.push_back(Entry{std::string(code), std::move(description.text), false});
}

SHOW_ENGINE void Legend::brk()
{
    if (!entries.empty()) entries.back().breakAfter = true;
}

StyledText Legend::renderEntry(const Entry& item, size_t codeWidth) const
{
    StyledText rendered(layout.codeOpen);
    rendered.append(item.code);
    rendered.append(layout.codeClose);
    if (layout.alignCodesOn) rendered.padTo(codeWidth);
    rendered.append(layout.separator);
    rendered.append(item.description);
    return rendered;
}

SHOW_ENGINE void Legend::finish()
{
    const size_t indent = out.indent();
    const StyledText heading(trimRight(title));
    if (entries.empty())
    {
        if (layout.keepHeadingOn && !title.empty()) out.emit(withIndent(indent, heading), false, true);
        return;
    }

    size_t codeWidth = 0;
    for (const Entry& item : entries)
        codeWidth = std::max(codeWidth, item.code.size() + layout.codeOpen.size() + layout.codeClose.size());

    const size_t continuation = layout.contIndent.value_or(layout.headingAloneOn ? 2 : title.size());
    const size_t available = out.avail();

    std::vector<StyledText> rendered;
    StyledText current = StyledText::spaces(indent);
    if (layout.headingAloneOn)
    {
        rendered.push_back(withIndent(indent, heading));
        current = StyledText::spaces(indent + continuation);
    }
    else
    {
        current.append(title);
    }

    size_t onLine = 0;
    bool forceBreak = false;
    for (const Entry& item : entries)
    {
        const StyledText text = renderEntry(item, codeWidth);
        if (onLine > 0)
        {
            const bool overflows = available > 0 && current.width() - indent + layout.joiner.size() + text.width() > available;
            const bool full = !layout.inlineOn || forceBreak || (layout.perLineCount > 0 && onLine >= layout.perLineCount) || overflows;
            if (full)
            {
                if (layout.inlineOn && layout.trailingJoinerOn) current.append(trimRight(layout.joiner));
                rendered.push_back(std::exchange(current, StyledText::spaces(indent + continuation)));
                onLine = 0;
                forceBreak = false;
            }
            else
            {
                current.append(layout.joiner);
            }
        }
        current.append(text);
        ++onLine;
        forceBreak = forceBreak || item.breakAfter;
    }
    rendered.push_back(std::move(current));
    out.emitRecord(std::move(rendered));
}

struct Table::Layout
{
    std::vector<size_t> visible;
    std::vector<size_t> widths;
    std::vector<size_t> gaps;
    std::vector<size_t> headerWidths;
    std::vector<size_t> starts;
    std::vector<std::optional<std::pair<size_t, size_t>>> groupSpans;
    size_t prefixWidth = 0;
    bool headerOverPrefix = false;

    size_t headerStart(size_t slot) const { return headerOverPrefix && slot == 0 ? 0 : starts[slot]; }
    size_t headerWidth(size_t slot) const { return headerOverPrefix && slot == 0 ? prefixWidth + widths[0] : widths[slot]; }

    size_t totalWidth() const
    {
        size_t total = prefixWidth;
        for (size_t slot = 0; slot < widths.size(); ++slot) total += widths[slot] + gaps[slot];
        return total;
    }
};

SHOW_ENGINE Table::Table(Builder& builder, const TableSpec& spec) : out(builder), layoutSpec(spec) {}

SHOW_ENGINE Table::~Table() = default;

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
    std::ranges::move(text.text.splitLines(), std::back_inserter(rawHeaderLines));
}

SHOW_ENGINE void Table::rowBegin()
{
    rows.emplace_back();
    inRow = true;
}

SHOW_ENGINE void Table::rowEnd()
{
    SHOW_ASSERT(inRow, "rowEnd without rowBegin");
    SHOW_ASSERT(rows.back().cells.size() <= columns.size(), "more CELL entries than COL entries");
    inRow = false;
}

Table::Row& Table::currentRow()
{
    SHOW_ASSERT(inRow, "a row entry outside ROWS_BEGIN/ROW_BEGIN");
    return rows.back();
}

SHOW_ENGINE void Table::cell(Composition content)
{
    currentRow().cells.push_back(Cell{CellState::PRESENT, std::move(content.text)});
}

SHOW_ENGINE void Table::cellEmpty()
{
    currentRow().cells.push_back(Cell{CellState::EMPTY, {}});
}

SHOW_ENGINE void Table::cellOmit()
{
    currentRow().cells.push_back(Cell{CellState::OMITTED, {}});
}

SHOW_ENGINE void Table::prefix(Composition content)
{
    currentRow().prefix = std::move(content.text);
}

SHOW_ENGINE void Table::suffix(Composition content)
{
    currentRow().suffix = std::move(content.text);
}

SHOW_ENGINE void Table::detailLine(size_t indent, Composition content)
{
    currentRow().details.emplace_back(indent, std::move(content.text));
}

SHOW_ENGINE void Table::flush()
{
    if (flushed) return;
    flushed = true;
    if (inRow) rowEnd();
    render();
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

    for(size_t slot = 0; slot < slots; ++slot)
    {
        const size_t index = layout.visible[slot];
        const Column& col = columns[index];
        for (const std::string& header : col.header) layout.headerWidths[slot] = std::max(layout.headerWidths[slot], header.size());

        size_t dataWidth = 0;
        for (const Row& row : rows)
        {
            if (index >= row.cells.size() || row.cells[index].state != CellState::PRESENT) continue;
            for (const TextRange range : lineRanges(row.cells[index].content.text())) dataWidth = std::max(dataWidth, range.length);
        }

        size_t& width = layout.widths[slot];
        if (col.spec.fixedWidth)
        {
            width = *col.spec.fixedWidth;
        }
        else
        {
            width = std::max<size_t>({col.spec.minWidth, col.spec.countHeader ? layout.headerWidths[slot] : 0, dataWidth});
            if (col.spec.maxWidth && width > *col.spec.maxWidth)
                width = std::max<size_t>(*col.spec.maxWidth, col.spec.minWidth);
        }
        if (slot + 1 < slots) layout.gaps[slot] = col.spec.gapWidth.value_or(layoutSpec.gapWidth);
    }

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
    return layout;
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
    const size_t slots = layout.visible.size();
    std::vector<StyledText> header;
    for (const StyledText& rawLine : rawHeaderLines) header.push_back(withIndent(indent, rawLine));
    if (!layoutSpec.showHeader) return header;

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

    if (layoutSpec.sepOn)
    {
        StyledText rule = StyledText::spaces(indent + (layout.headerOverPrefix ? 0 : layout.prefixWidth));
        for (size_t slot = 0; slot < slots; ++slot)
        {
            rule.append(layout.headerWidth(slot), layoutSpec.sepFill);
            if (slot + 1 == slots) continue;
            rule.append(layoutSpec.sepJoint);
            if (layout.gaps[slot] > layoutSpec.sepJoint.size())
                rule.append(layout.gaps[slot] - layoutSpec.sepJoint.size(), layoutSpec.sepGapFill);
        }
        header.push_back(std::move(rule));
    }
    return header;
}

SHOW_ENGINE std::vector<StyledText> Table::renderRow(const Layout& layout, const Row& row) const
{
    static const StyledText nothing;

    const size_t indent = out.indent();
    const size_t slots = layout.visible.size();

    const auto present = [&](size_t slot) -> const StyledText*
    {
        const size_t index = layout.visible[slot];
        if (index >= row.cells.size() || row.cells[index].state != CellState::PRESENT) return nullptr;
        return &row.cells[index].content;
    };

    bool allFit = true;
    for (size_t slot = 0; allFit && slot < slots; ++slot)
        if (const StyledText* cell = present(slot))
            allFit = cell->width() <= layout.widths[slot] && cell->text().find('\n') == std::string::npos;

    std::vector<std::vector<StyledText>> cellLines;
    size_t lineCount = 1;
    if (!allFit)
    {
        cellLines.resize(slots);
        for (size_t slot = 0; slot < slots; ++slot)
        {
            if (const StyledText* cell = present(slot))
                cellLines[slot] = fitCell(*cell, layout.widths[slot], columns[layout.visible[slot]].spec.overflow);
            lineCount = std::max(lineCount, cellLines[slot].size());
        }
    }
    const auto firstLineOf = [&](size_t slot) -> const StyledText&
    {
        if (allFit)
        {
            const StyledText* cell = present(slot);
            return cell ? *cell : nothing;
        }
        return cellLines[slot].empty() ? nothing : cellLines[slot].front();
    };

    std::vector<size_t> starts;
    if (lineCount > 1) starts.resize(slots);

    StyledText first = StyledText::spaces(indent);
    size_t cursor = 0;
    if (layout.prefixWidth > 0 || !row.prefix.empty())
    {
        first.append(row.prefix);
        cursor = std::max(row.prefix.width(), layout.prefixWidth);
        first.padTo(indent + cursor);
    }
    for (size_t slot = 0; slot < slots; ++slot)
    {
        if (!starts.empty()) starts[slot] = cursor;
        cursor += first.appendAligned(firstLineOf(slot), layout.widths[slot], columns[layout.visible[slot]].spec.cellAlign);
        if (slot + 1 == slots) continue;
        first.append(layout.gaps[slot], ' ');
        cursor += layout.gaps[slot];
    }
    first.rstrip();
    if (!row.suffix.empty())
    {
        first.append(layoutSpec.suffixGapWidth, ' ');
        first.append(row.suffix);
    }

    std::vector<StyledText> rendered;
    rendered.push_back(std::move(first));

    for (size_t lineIndex = 1; lineIndex < lineCount; ++lineIndex)
    {
        StyledText line = StyledText::spaces(indent);
        size_t lineCursor = 0;
        for (size_t slot = 0; slot < slots; ++slot)
        {
            if (cellLines[slot].size() <= lineIndex) continue;
            const ColSpec& spec = columns[layout.visible[slot]].spec;
            advanceTo(line, lineCursor, starts[slot] + spec.contIndent);
            const size_t width = layout.widths[slot] > spec.contIndent ? layout.widths[slot] - spec.contIndent : 0;
            lineCursor += line.appendAligned(cellLines[slot][lineIndex], width, spec.cellAlign);
        }
        rendered.push_back(std::move(line));
    }

    for (const auto& [detailIndent, text] : row.details)
        for (const StyledText& detailLine : text.splitLines())
            rendered.push_back(withIndent(indent + detailIndent, detailLine));
    return rendered;
}

SHOW_ENGINE void Table::render()
{
    if (std::ranges::none_of(columns, &Column::visible)) return;
    if (rows.empty() && !layoutSpec.headerIfEmpty) return;

    Layout layout = measure();
    fitToTerminal(layout);

    size_t position = layout.prefixWidth;
    layout.starts.resize(layout.visible.size());
    for (size_t slot = 0; slot < layout.visible.size(); ++slot)
    {
        layout.starts[slot] = position;
        position += layout.widths[slot] + layout.gaps[slot];
    }
    out.setLastTableWidth(position);

    std::vector<StyledText> header = renderHeader(layout);
    if (!header.empty()) out.emitRecord(std::move(header));
    for (const Row& row : rows) out.emitRecord(renderRow(layout, row));
}
}
