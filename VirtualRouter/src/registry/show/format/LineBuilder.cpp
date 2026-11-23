// LineBuilder.cpp

#include "registry/show/format/LineBuilder.h"

#include <algorithm>

#include "registry/show/format/Reserve.hpp"

namespace show::formatter
{
size_t Builder::avail() const noexcept
{
    if (opts.width == 0) return 0;
    return opts.width > indentWidth ? opts.width - indentWidth : 1;
}

SHOW_ENGINE void Builder::line(Composition content)
{
    // Most lines hold no newline: one record of one line, with nothing to split.
    if (content.text.text().find('\n') == std::string::npos)
    {
        emit(withIndent(indentWidth, content.text), false, true);
        return;
    }
    emitContinued(withIndent(indentWidth, content.text), indentWidth + content.hang.value_or(0));
}

void Builder::reserve(size_t count, size_t bytes)
{
    if (!kvBlocks.empty()) return;
    reserveHuge(built.records, built.records.size() + count);
    reserveHuge(built.text, built.text.size() + bytes);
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
    state.mark = sinkSize();

    // Open from before its heading is written, and open to being dropped until its body mark is known: the heading must not be handed out.
    openSections.push_back(OpenSection{state.mark, SIZE_MAX});
    if (spec.blankBeforeOn) blank();
    if (heading) line(std::move(*heading));
    state.savedIndent = indentWidth;
    indentWidth += spec.indentWidth;
    state.bodyMark = sinkSize();
    openSections.back().bodyMark = state.bodyMark;
    return state;
}

SHOW_ENGINE void Builder::sectionEnd(const SectionState& state)
{
    if (!openSections.empty()) openSections.pop_back();
    indentWidth = state.savedIndent;
    if (sinkSize() == state.bodyMark)
    {
        switch (state.spec.emptyMode)
        {
            case OnEmpty::DROP:
                sinkTruncate(state.mark);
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
        writeKv(entry, spec.sepFirstOn, std::max<size_t>(keyColumnsOf(spec, widest, entry), spec.keyMinWidth));
    }
}

size_t Builder::keyColumnsOf(const KvSpec& spec, const std::vector<std::pair<size_t, size_t>>& widest, const PendingKeyValue& entry)
{
    // A fixed value column wins; with the separator after the key, the separator ends at it.
    if (spec.valueColumn > 0)
    {
        if (spec.sepFirstOn) return spec.valueColumn;
        return spec.valueColumn > entry.separator.size() ? spec.valueColumn - entry.separator.size() : 0;
    }
    const auto level = std::ranges::find(widest, entry.indent, &std::pair<size_t, size_t>::first);
    return (level == widest.end() ? 0 : level->second) + spec.gapWidth;
}

SHOW_ENGINE void Builder::emit(const StyledText& source, bool isRaw, bool newRecord)
{
    if (!kvBlocks.empty())
    {
        StyledText held = source;
        if (!isRaw) held.rstrip();
        kvBlocks.back().items.emplace_back(PendingLine{std::move(held), isRaw, newRecord});
        return;
    }

    appendLine(source, isRaw, newRecord);
    if (lineSink) flushFinished();
}

void Builder::appendLine(const StyledText& text, bool isRaw, bool newRecord)
{
    // A line that is not raw loses its trailing spaces, and a style run past the end of what is left loses its tail.
    std::string_view body = text.text();
    if (!isRaw) body = trimRight(body);
    if (newRecord || (handedOver == 0 && built.records.empty())) ++record;

    Output::Record rec;
    rec.offset = static_cast<uint32_t>(built.text.size());
    rec.length = static_cast<uint32_t>(body.size());
    rec.record = record;
    rec.raw = isRaw;
    rec.runOffset = static_cast<uint32_t>(built.runs.size());
    for (const StyleRun& run : text.runs())
    {
        if (!isRaw && run.begin >= body.size()) continue;
        built.runs.push_back({run.begin, isRaw ? run.end : std::min(run.end, body.size()), run.style});
    }
    rec.runCount = static_cast<uint32_t>(built.runs.size()) - rec.runOffset;
    built.text.append(body);
    built.text.push_back('\n');
    built.records.push_back(rec);
}

SHOW_ENGINE void Builder::emitRecord(std::vector<StyledText> texts, bool isRaw)
{
    bool first = true;
    for (StyledText& text : texts)
    {
        emit(text, isRaw, first);
        first = false;
    }
}

SHOW_ENGINE Builder::~Builder() = default;

SHOW_ENGINE void Builder::flushFinished(bool force)
{
    if (!lineSink || !kvBlocks.empty()) return;
    const size_t total = handedOver + built.records.size();
    // From the innermost section out: one can still be dropped, heading and all, while everything after its heading is itself still
    // held back. (An inner section that is dropped leaves the body of the one around it empty again.)
    size_t limit = total;
    for (auto section = openSections.rbegin(); section != openSections.rend(); ++section)
        if (section->bodyMark == SIZE_MAX || limit <= section->bodyMark) limit = std::min(limit, section->mark);
    if (limit <= handedOver) return;
    const size_t count = limit - handedOver;
    if (!force && count < sinkChunk) return;
    lineSink->take(built, count);
    built.dropFront(count);
    handedOver += count;
}

SHOW_ENGINE Output Builder::finish()
{
    SHOW_ASSERT(kvBlocks.empty(), "unterminated KV_BLOCK");
    if (lineSink) flushFinished(true);
    return std::exchange(built, {});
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
    return kvBlocks.empty() ? handedOver + built.records.size() : kvBlocks.back().items.size();
}

void Builder::sinkTruncate(size_t size)
{
    if (kvBlocks.empty())
    {
        // Positions count from the start of the show; a section is only ever dropped back to a line that was not handed over.
        const size_t at = size - handedOver;
        if (size >= handedOver && at < built.records.size())
        {
            built.text.resize(built.records[at].offset);
            built.runs.resize(built.records[at].runOffset);
            built.records.resize(at);
        }
    }
    else kvBlocks.back().items.resize(size);
}
}
