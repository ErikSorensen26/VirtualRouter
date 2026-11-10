// ShowRenderer.cpp

#include "ShowRenderer.h"

#include <string>

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "command/show/Formats.h"
#include "registry/show/ShowInterpreter.h"
#include "registry/show/ShowEngine.h"
#include "registry/show/ShowJson.h"

namespace action
{
namespace
{
// Renders an already-found root element, so the hash-based overload never re-hashes a name just to look it up again.
void renderShow(cli::Context& ctx, const show::Formats& formats, const show::Element& root,
                 show::ShowContext& values, std::span<const uint32_t> cmdWords)
{
    auto& controller = ctx.terminal.controller;

    show::formatter::Builder out;
    show::Interpreter interpreter(out, values);
    if (ctx.terminal.showJson)
    {
        // An API front end wants the structure the format declares, not the text.
        interpreter.emitJson(ctx.terminal.showJson);
        interpreter.render(show::Node(formats, root), cmdWords);
        return;
    }
    interpreter.render(show::Node(formats, root), cmdWords);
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

void runShow(cli::Context& ctx, std::string_view format, show::ShowContext& values, std::span<const uint32_t> cmdWords)
{
    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(format) : nullptr;
    if (!root)
    {
        ctx.terminal.controller.print("% No show format '" + std::string(format) + "'\r\n");
        return;
    }
    renderShow(ctx, *formats, *root, values, cmdWords);
}

void runShow(cli::Context& ctx, uint32_t formatHash, show::ShowContext& values, std::span<const uint32_t> cmdWords)
{
    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(formatHash) : nullptr;
    if (!root)
    {
        ctx.terminal.controller.print("% No show format for that command\r\n");
        return;
    }
    renderShow(ctx, *formats, *root, values, cmdWords);
}

void runShow(cli::Context& ctx, std::string_view format, std::span<const uint32_t> words)
{
    // show::viewOf is disabled and tryShowOn is the only way a show resolves its ShowContext, so a SHOW_ACTION handler reaching this words-only overload has no data source.
    ctx.terminal.controller.print("% No data source for show format '" + std::string(format) + "'\r\n");
}
}
