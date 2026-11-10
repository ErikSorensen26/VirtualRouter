// ShowExecutor.cpp

#include "ShowExecutor.hpp"

#include "cli/execution/ExecutorUtils.hpp"
#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "command/show/Formats.h"

// tryShowOn<Eigrp> below needs Eigrp's complete type (D::PropTree, takeSnapshot()); every
// protocol wired through DEFINE_CONFIG_REGISTRY_WITH_CONTEXT adds one include here.
#include "routing/eigrp/core/Eigrp.h"

namespace cli::execution
{
bool handleShow(cli::Context& ctx, const tree::CommandNode& n, std::span<const uint32_t> words)
{
    if (!n.hasShow()) return false;

    const uint32_t formatHash = n.showFormatHash();
    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(formatHash) : nullptr;
    if (!root) return false;

    if (ctx.pendingCtxField != Context::NO_FIELD && !utils::collapsePendingField(ctx, ctx.pendingCtxField))
        return false;

    bool ok = false;
    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        if (ok) return;
        ok = tryShowOn<typename Entry::type>(ctx, formatHash, words);
    });

    return ok;
}
}
