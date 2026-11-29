// ShowRenderer.cpp

#include "ShowRenderer.h"

#include <optional>
#include <regex>
#include <string>
#include <vector>

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "command/show/Formats.h"
#include "registry/show/ShowInterpreter.h"
#include "registry/show/ShowEngine.h"
#include "registry/show/ShowJson.h"
#include "registry/show/global/GlobalShow.h"

namespace
{
/// @brief Decides, line by line, what a `| include|exclude|begin <regex>` filter lets through.
class LineFilter
{
public:
    explicit LineFilter(const cli::CliSession::OutputFilter& f) : filter(f)
    {
        if (filter.mode == cli::CliSession::OutputFilter::Mode::NONE) return;
        try { re.emplace(filter.pattern); }
        catch (const std::regex_error&) { re.reset(); } // Not a regex: it matches as plain text.
    }

    bool active() const { return filter.mode != cli::CliSession::OutputFilter::Mode::NONE; }

    /// @brief True when @p line is kept; lines must be offered in order, since `begin` keeps from its first match on.
    bool keep(const std::string& line)
    {
        using Mode = cli::CliSession::OutputFilter::Mode;
        if (!active()) return true;
        bool hit;
        try
        {
            hit = re ? std::regex_search(line, *re) : line.find(filter.pattern) != std::string::npos;
        }
        catch (const std::regex_error&)
        {
            // A pattern can also fail while matching, not just when compiled (complexity or stack limits): fall back.
            re.reset();
            hit = line.find(filter.pattern) != std::string::npos;
        }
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

private:
    const cli::CliSession::OutputFilter& filter;
    std::optional<std::regex> re;
    bool started = false;
};
}

namespace show
{
namespace
{
bool renderShow(cli::Context& ctx, const show::Formats& formats, const show::Element& root,
                show::ShowContext& values, std::span<const uint32_t> cmdWords, std::span<const std::string> typedValues)
{
    auto& controller = ctx.terminal.controller;

    // The values typed on the line are what a format's `@N` names.
    values.setArguments(typedValues);

    // A stat serves a format only if the sections the typed words select read nothing it lacks. Render once into a
    // scratch builder to find out; the props that render fetched stay cached for the one that follows.
    if (values.requiresKnownNames())
    {
        show::formatter::Builder scratch;
        show::Interpreter probe(scratch, values);
        probe.render(show::Node(formats, root), cmdWords);
        if (values.unserved()) return false;

        // Values typed on the line that no prop of the format was called with would be silently ignored: refuse them.
        if (!typedValues.empty() && !values.argumentsUsed())
        {
            ctx.terminal.showUnservedArgument = true;
            return false;
        }
    }

    show::formatter::Builder out;
    show::Interpreter interpreter(out, values);
    if (ctx.terminal.showJson)
    {
        // An API front end wants the structure the format declares, not the text.
        interpreter.emitJson(ctx.terminal.showJson);
        interpreter.render(show::Node(formats, root), cmdWords);
        return true;
    }
    interpreter.render(show::Node(formats, root), cmdWords);
    const show::formatter::Output result = out.finish();

    // Split into lines first, so an output filter can drop whole lines; a run of one style still goes out as one print.
    LineFilter lineFilter(ctx.terminal.outputFilter);
    const auto segments = result.segments(); // Held here: kept points into it.
    std::vector<const show::formatter::Segment*> kept;
    if (lineFilter.active())
    {
        std::vector<const show::formatter::Segment*> line;
        std::string text;
        const auto flush = [&] {
            if (lineFilter.keep(text)) kept.insert(kept.end(), line.begin(), line.end());
            line.clear();
            text.clear();
        };
        for (const show::formatter::Segment& seg : segments)
        {
            line.push_back(&seg);
            if (seg.text == "\n") flush();
            else text += seg.text;
        }
        if (!line.empty()) flush();
    }
    else
    {
        for (const show::formatter::Segment& seg : segments) kept.push_back(&seg);
    }

    // Runs of one style go out as one print, which is what the terminal pays for per call.
    std::string pending = "\r\n";
    cli::Style pendingStyle;
    for (const show::formatter::Segment* segPtr : kept)
    {
        const show::formatter::Segment& seg = *segPtr;
        const bool newline = seg.text == "\n";
        const cli::Style style = newline ? cli::Style{} : seg.style;
        if (style != pendingStyle && !pending.empty())
        {
            controller.print(pending, pendingStyle);
            pending.clear();
        }
        pendingStyle = style;
        if (newline) pending += "\r\n";
        else pending += seg.text;
    }
    if (!pending.empty()) controller.print(pending, pendingStyle);
    return true;
}
}

bool runShow(cli::Context& ctx, std::string_view format, show::ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues)
{
    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(format) : nullptr;
    if (!root)
    {
        ctx.terminal.controller.print("% No show format '" + std::string(format) + "'\r\n");
        return false;
    }
    return renderShow(ctx, *formats, *root, values, cmdWords, typedValues);
}

bool runShow(cli::Context& ctx, uint32_t formatHash, show::ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues)
{
    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(formatHash) : nullptr;
    if (!root)
    {
        ctx.terminal.controller.print("% No show format for that command\r\n");
        return false;
    }
    return renderShow(ctx, *formats, *root, values, cmdWords, typedValues);
}

void runShow(cli::Context& ctx, std::string_view format, std::span<const uint32_t> words)
{
    show::ShowContext values = show::ShowContext::ofStat(show::statOf(ctx.terminal.engine.global));
    runShow(ctx, format, values, words);
}

std::string filterOutput(cli::Context& ctx, const std::string& text)
{
    LineFilter lineFilter(ctx.terminal.outputFilter);
    if (!lineFilter.active()) return text;

    std::string out;
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find('\n', start);
        const size_t next = end == std::string::npos ? text.size() : end + 1;
        std::string line = text.substr(start, (end == std::string::npos ? text.size() : end) - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (lineFilter.keep(line)) out.append(text, start, next - start);
        start = next;
    }
    return out;
}
}
