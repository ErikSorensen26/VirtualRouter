// PrivilegedActions.cpp

#include "PrivilegedActions.h"

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "registry/serializer/ConfigSerializer.hpp"
#include "registry/serializer/ConfigWriter.hpp"
#include "registry/config/global/GlobalRegistry.h"

namespace
{
std::string renderRunningConfig(cli::Context& ctx)
{
    cli::CliEngine& engine = ctx.terminal.engine;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer serializer(engine.getCommandPathIndex(), writer);
    serializer.serialize<config::Global>(engine.global.getConfigs());

    return writer.take();
}

std::string toTerminalText(const std::string& configText)
{
    std::string_view text = configText;
    while (text.ends_with('\n'))
        text.remove_suffix(1);

    std::string out = "\r\n";
    out.reserve(out.size() + text.size());
    for (char c : text)
    {
        if (c == '\n')
            out += "\r\n";
        else
            out += c;
    }
    return out;
}
}

DEFINE_ACTION(PrivExec, SHOW_RUNNING_CONFIG, ctx)
{
    ctx.terminal.controller.print(toTerminalText(renderRunningConfig(ctx)));
}

DEFINE_ACTION(PrivExec, WRITE_TERMINAL, ctx)
{
    ctx.terminal.controller.print(toTerminalText(renderRunningConfig(ctx)));
}

DEFINE_ACTION(PrivExec, WRITE_MEMORY, ctx)
{
    core::Global& global = ctx.terminal.engine.global;

    const bool ok = global.getFileSystem().writeFile(
        global.getStartupFiles().routerConfigFile, renderRunningConfig(ctx));

    ctx.terminal.controller.print(ok ? "Building configuration...\r\n[OK]\r\n"
                                      : "Building configuration...\r\n% Write failed\r\n");
}

DEFINE_ACTION(PrivExec, WRITE_ERASE, ctx)
{
    core::Global& global = ctx.terminal.engine.global;

    global.getFileSystem().removeFile(global.getStartupFiles().routerConfigFile);

    ctx.terminal.controller.print(
        "Erasing the nvram filesystem will remove all configuration files! Continue? [confirm]\r\n"
        "[OK]\r\nErase of nvram: complete\r\n");
}
