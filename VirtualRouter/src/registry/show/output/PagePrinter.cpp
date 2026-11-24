// PagePrinter.cpp

#include "registry/show/output/PagePrinter.h"

namespace show
{
LineFilter::LineFilter(const cli::OutputFilter& f) : filter(f)
{
    if (!active()) return;
    try { re.emplace(filter.pattern); }
    catch (const std::regex_error&) { re.reset(); } // Not a regex: it matches as plain text.
}

bool LineFilter::keep(const std::string& line)
{
    using Mode = cli::OutputFilter::Mode;
    if (!active()) return true;
    const bool hit = matches(line);
    switch (filter.mode)
    {
        case Mode::INCLUDE: return hit;
        case Mode::EXCLUDE: return !hit;
        case Mode::BEGIN:
            started = started || hit;
            return started;
        case Mode::NONE: break;
    }
    return true;
}

bool LineFilter::matches(const std::string& line)
{
    try
    {
        if (re) return std::regex_search(line, *re);
    }
    catch (const std::regex_error&)
    {
        // A pattern can also fail while matching, not just when compiled (complexity or stack limits): fall back.
        re.reset();
    }
    return line.find(filter.pattern) != std::string::npos;
}

void PagePrinter::print(const formatter::Output& page)
{
    const std::vector<formatter::Segment> segments = page.segments();
    if (!filter.active())
    {
        for (const formatter::Segment& segment : segments) write(segment);
        return;
    }
    for (const formatter::Segment* segment : filtered(segments)) write(*segment);
}

void PagePrinter::finish()
{
    if (!pending.empty()) controller.print(pending, pendingStyle);
}

std::vector<const formatter::Segment*> PagePrinter::filtered(const std::vector<formatter::Segment>& segments)
{
    std::vector<const formatter::Segment*> kept;
    std::vector<const formatter::Segment*> line;
    std::string text;
    const auto endLine = [&] {
        if (filter.keep(text)) kept.insert(kept.end(), line.begin(), line.end());
        line.clear();
        text.clear();
    };
    for (const formatter::Segment& segment : segments)
    {
        line.push_back(&segment);
        if (segment.text == "\n") endLine();
        else text += segment.text;
    }
    if (!line.empty()) endLine();
    return kept;
}

void PagePrinter::write(const formatter::Segment& segment)
{
    const bool newline = segment.text == "\n";
    const cli::Style style = newline ? cli::Style{} : segment.style;
    if (style != pendingStyle && !pending.empty())
    {
        controller.print(pending, pendingStyle);
        pending.clear();
    }
    pendingStyle = style;
    if (newline) pending += "\r\n";
    else pending += segment.text;
}
}
