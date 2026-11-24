// EigrpActions.cpp

#include "EigrpActions.h"

#include <string>
#include <string_view>

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "registry/serializer/RunningConfig.h"
#include "registry/config/global/GlobalRegistry.h"

#if 0 // temporarily disabled: EigrpActions.h is disabled (handler functions not yet implemented)
namespace action
{
DEFINE_ACTION(EigrpActions, CLEAR_NEIGHBORS, ctx, b)
{
    core::Global& global = ctx.terminal.engine.global;

    global.getFileSystem().removeFile(global.getStartupFiles().routerConfigFile);

    if (b.soft())
        ctx.terminal.controller.print("\nsoft clear");
    else
        ctx.terminal.controller.print("\nregular clear");
}
}
#endif
