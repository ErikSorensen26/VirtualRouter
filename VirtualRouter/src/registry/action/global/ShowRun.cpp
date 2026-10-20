// ShowRun.cpp

#include "ShowRun.h"

#include <string>

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "command/show/Formats.h"
#include "registry/show/ShowInterpreter.h"
#include "registry/show/ShowViews.h"
#include "registry/show/ShowEngine.h"

namespace action
{
void runShow(cli::Context& ctx, std::string_view format, const ShowHashes& words)
{
    auto& controller = ctx.terminal.controller;

    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(format) : nullptr;
    if (!root)
    {
        controller.print("% No show format '" + std::string(format) + "'\r\n");
        return;
    }

    std::optional<show::ShowContext> values = show::viewOf(format, ctx.terminal.engine.global);
    if (!values)
    {
        controller.print("% No data source for show format '" + std::string(format) + "'\r\n");
        return;
    }

    show::formatter::Builder out;
    show::Interpreter(out, *values).render(show::Node(*formats, *root), words);
    const show::formatter::Output result = out.finish();

    // Runs of one style go out as one print, which is what the terminal pays for per call.
    std::string pending = "\r\n";
    cli::Style pendingStyle;
    for (const show::formatter::Segment& seg : result.segments())
    {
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
}
}
