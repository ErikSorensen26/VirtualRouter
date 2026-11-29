// Legend.cpp

#include "registry/show/format/Legend.h"

#include <algorithm>
#include <utility>

namespace show::formatter
{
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

size_t Legend::widestCode() const
{
    size_t widest = 0;
    for (const Entry& item : entries)
        widest = std::max(widest, item.code.size() + layout.codeOpen.size() + layout.codeClose.size());
    return widest;
}

std::vector<StyledText> Legend::layOut(size_t indent) const
{
    const size_t codeWidth = widestCode();
    const size_t continuation = layout.contIndent.value_or(layout.headingAloneOn ? 2 : title.size());
    const size_t available = out.avail();

    std::vector<StyledText> rendered;
    StyledText current = StyledText::spaces(indent);
    if (layout.headingAloneOn)
    {
        rendered.push_back(withIndent(indent, StyledText(trimRight(title))));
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
    return rendered;
}

SHOW_ENGINE void Legend::finish()
{
    const size_t indent = out.indent();
    if (entries.empty())
    {
        if (layout.keepHeadingOn && !title.empty()) out.emit(withIndent(indent, StyledText(trimRight(title))), false, true);
        return;
    }
    out.emitRecord(layOut(indent));
}
}
