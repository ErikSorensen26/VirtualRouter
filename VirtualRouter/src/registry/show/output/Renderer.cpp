// Renderer.cpp

#include "registry/show/output/Renderer.h"

#include <malloc.h>
#include <string>

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "command/show/Formats.h"
#include "registry/show/interpret/Interpreter.h"
#include "registry/show/format/Legend.h"
#include "registry/show/format/LineBuilder.h"
#include "registry/show/format/Output.h"
#include "registry/show/format/Table.h"
#include "registry/show/output/Json.h"
#include "registry/show/output/PagePrinter.h"
#include "registry/show/output/Pager.h"

namespace show
{
namespace
{
// Lines one page hands to the terminal, and so also the row count from which a table streams its rows.
constexpr size_t PAGE_LINES = 128;

// A sink that takes the finished lines of a render and keeps none: what a render whose text is not wanted writes into.
class DiscardSink final : public formatter::LineSink
{
public:
    void take(const formatter::Output&, size_t) override {}
};

// One show to render: the format and what its names and sections are chosen by.
struct Render
{
    Node root;
    ShowContext& values;
    std::span<const uint32_t> cmdWords;

    // Renders into out; with json, the structure is recorded there too.
    void into(formatter::Builder& out, JsonBuilder* json, size_t streamFrom) const
    {
        Interpreter interpreter(out, values);
        if (json) interpreter.emitJson(json);
        interpreter.setStreaming(streamFrom);
        interpreter.render(root, cmdWords);
    }

    // Renders for what it reads or records only: the text is dropped as it is written, so none of it is held.
    void withoutText(JsonBuilder* json) const
    {
        DiscardSink discard;
        formatter::Builder out;
        out.setSink(&discard, 64);
        into(out, json, SIZE_MAX);
    }
};

// A show of thousands of rows builds arrays of hundreds of kilobytes, which the allocator would hand back to the
// system when the show ends; keeping a few tens of megabytes makes the next show start warm. Process-wide, set once.
void tuneAllocator()
{
    static const bool tuned [[maybe_unused]] = [] {
        mallopt(M_MMAP_THRESHOLD, 8 << 20);
        mallopt(M_TRIM_THRESHOLD, 32 << 20);
        mallopt(M_TOP_PAD, 4 << 20);
        return true;
    }();
}

/*
 * Whether the stat serves the format: the sections the typed words select read nothing it lacks, and the values
 *        typed on the line are put to use. Prints nothing, so a stat that does not serve the format costs only this.
 */
bool serves(cli::Context& ctx, const Render& render, bool hasTypedValues)
{
    if (!render.values.requiresKnownNames()) return true;

    render.withoutText(nullptr);
    if (render.values.unserved()) return false;

    // Values typed on the line that no prop of the format was called with would be silently ignored: refuse them.
    if (hasTypedValues && !render.values.argumentsUsed())
    {
        ctx.terminal.showUnservedArgument = true;
        return false;
    }
    return true;
}

/*
 * Prints the show a page at a time: the pager runs the render on a stack of its own and stops it once a page is
 *        full, so the first page is printed before the render is done, and a long table streams its rows.
 *
 * Nothing here outlives the call, so the render sees the same context on every page.
 */
void printPaged(cli::Context& ctx, const Render& render)
{
    auto body = [&](formatter::Builder& builder) { render.into(builder, nullptr, PAGE_LINES); };
    Pager pager(body);
    PagePrinter printer(ctx.terminal.controller, ctx.terminal.outputFilter);
    formatter::Output page;
    for (bool more = true; more;)
    {
        more = pager.next(page, PAGE_LINES);
        printer.print(page);
    }
    printer.finish();
}

bool renderShow(cli::Context& ctx, const Formats& formats, const Element& root, ShowContext& values,
                std::span<const uint32_t> cmdWords, std::span<const std::string> typedValues)
{
    tuneAllocator();

    // The values typed on the line are what a format's `@N` names.
    values.setArguments(typedValues);

    const Render render{Node(formats, root), values, cmdWords};
    if (!serves(ctx, render, !typedValues.empty())) return false;

    // An API front end wants the structure the format declares, not the text.
    if (ctx.terminal.showJson) render.withoutText(ctx.terminal.showJson);
    else printPaged(ctx, render);
    return true;
}
}

bool runShow(cli::Context& ctx, std::string_view format, ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues)
{
    const Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const Element* root = formats ? formats->find(format) : nullptr;
    if (!root)
    {
        ctx.terminal.controller.print("% No show format '" + std::string(format) + "'\r\n");
        return false;
    }
    return renderShow(ctx, *formats, *root, values, cmdWords, typedValues);
}

bool runShow(cli::Context& ctx, uint32_t formatHash, ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues)
{
    const Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const Element* root = formats ? formats->find(formatHash) : nullptr;
    if (!root)
    {
        ctx.terminal.controller.print("% No show format for that command\r\n");
        return false;
    }
    return renderShow(ctx, *formats, *root, values, cmdWords, typedValues);
}
}
