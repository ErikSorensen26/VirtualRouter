// Output.cpp

#include "registry/show/format/Output.h"

namespace show::formatter
{
void Output::append(const Output& from, size_t first, size_t count)
{
    if (count == 0) return;
    const size_t end = first + count;
    const uint32_t textFrom = from.records[first].offset;
    const size_t textTo = end < from.records.size() ? from.records[end].offset : from.text.size();
    const uint32_t runFrom = from.records[first].runOffset;
    const size_t runTo = end < from.records.size() ? from.records[end].runOffset : from.runs.size();

    const auto textBase = static_cast<uint32_t>(text.size());
    const auto runBase = static_cast<uint32_t>(runs.size());
    text.append(from.text, textFrom, textTo - textFrom);
    runs.insert(runs.end(), from.runs.begin() + runFrom, from.runs.begin() + static_cast<std::ptrdiff_t>(runTo));
    for (size_t at = first; at < end; ++at)
    {
        Record moved = from.records[at];
        moved.offset = moved.offset - textFrom + textBase;
        moved.runOffset = moved.runOffset - runFrom + runBase;
        records.push_back(moved);
    }
}

void Output::dropFront(size_t count)
{
    if (count == 0) return;
    if (count >= records.size())
    {
        clear();
        return;
    }
    const uint32_t bytes = records[count].offset;
    const uint32_t runCut = records[count].runOffset;
    text.erase(0, bytes);
    runs.erase(runs.begin(), runs.begin() + runCut);
    records.erase(records.begin(), records.begin() + static_cast<std::ptrdiff_t>(count));
    for (Record& r : records)
    {
        r.offset -= bytes;
        r.runOffset -= runCut;
    }
}

Line Output::line(size_t index) const
{
    const Record& r = records[index];
    return Line{std::string_view(text).substr(r.offset, r.length), r.record, r.raw,
                std::span<const StyleRun>(runs).subspan(r.runOffset, r.runCount)};
}

std::vector<Segment> Line::segments() const
{
    std::vector<Segment> result;
    appendSegments(result);
    return result;
}

void Line::appendSegments(std::vector<Segment>& result) const
{
    const std::string_view whole = text;
    const size_t first = result.size();
    const auto push = [&](size_t begin, size_t end, const cli::Style& style)
    {
        if (begin == end) return;
        if (result.size() > first && result.back().style == style)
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

    if (result.size() == first) result.push_back({whole, cli::Style{}});
}

std::vector<Segment> Output::segments() const
{
    std::vector<Segment> result;
    result.reserve(records.size() * 2);
    for (size_t index = 0; index < records.size(); ++index)
    {
        line(index).appendSegments(result);
        result.push_back({"\n", cli::Style{}});
    }
    return result;
}

StyledText::~StyledText() = default;
}
