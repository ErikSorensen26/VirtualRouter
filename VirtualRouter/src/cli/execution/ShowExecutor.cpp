// ShowExecutor.cpp

#include "ShowExecutor.hpp"

#include <string>

#include "cli/execution/ExecutorUtils.hpp"
#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "command/show/Formats.h"
#include "command/show/nodes/FormatNode.hpp"
#include "routing/bgp/BgpProcess.h"
#include "routing/eigrp/core/Eigrp.h"
#include "routing/ospf/OspfProcess.h"
#include "registry/show/ShowJson.h"
#include "registry/show/global/BgpShow.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/show/global/OspfShow.h"
#include "registry/show/global/SystemShow.h"
#include "registry/show/global/GlobalShow.h"

// A protocol that loses its stat, or is incomplete here, would make tryShowOn silently print nothing.
static_assert(show::HasStat<core::Global>, "Global must carry a [[= show::Statistic{}]] member");
static_assert(show::HasStat<routing::ospf::OspfProcess>, "OspfProcess must be complete here and carry a [[= show::Statistic{}]] member");
static_assert(show::HasStat<routing::bgp::BgpProcess>, "BgpProcess must be complete here and carry a [[= show::Statistic{}]] member");
static_assert(show::HasStat<routing::eigrp::Eigrp>, "Eigrp must be complete here and carry a [[= show::Statistic{}]] member");

namespace
{
// True when the format has an <empty> branch anywhere: the text it prints for having nothing to show.
bool definesEmptyState(show::Node node)
{
    if (node.type() == show::Element::Type::EMPTY) return true;
    for (show::Node child : node)
        if (definesEmptyState(child)) return true;
    return false;
}

}

namespace cli::execution
{
// A show for a feature this router does not have: the text says so, and the session notes it for an API front end.
static void featureUnavailable(cli::Context& ctx)
{
    ctx.terminal.showUnavailable = true;
    ctx.terminal.controller.print("\r\n% That feature is not available on this router\r\n");
}

bool handleShow(cli::Context& ctx, const tree::CommandNode& n, std::span<const uint32_t> words, std::span<const std::string> typedValues,
                std::string_view line)
{
    if (!n.hasShow()) return false;

    const uint32_t formatHash = n.showFormatHash();
    const show::Formats* formats = ctx.terminal.engine.global.getShowFormats();
    const show::Element* root = formats ? formats->find(formatHash) : nullptr;
    if (!root) return false;

    if (ctx.pendingCtxField != Context::NO_FIELD && !utils::collapsePendingField(ctx, ctx.pendingCtxField))
        return false;

    // A show renders the stat of the scope its line runs in, and nothing else.
    bool ok = false;
    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        if (ok) return;
        ok = tryShowOn<typename Entry::type>(ctx, formatHash, words, typedValues);
    });
    if (ok) return true;

    // The scope's stat served the format's names but the format never read the values typed on the line.
    if (ctx.terminal.showUnservedArgument)
    {
        ctx.terminal.showUnservedArgument = false;
        ctx.terminal.showUnavailable = true;
        ctx.terminal.controller.print("\r\n% '" + std::string(line) + "' is not supported by this router\r\n");
        return true;
    }

    // `show ip protocols` lists whatever protocols exist; with none in scope it prints only its header, as a router does.
    if (formatHash == ::utils::tokenHash("ip-protocols"))
    {
        if (ctx.terminal.showJson)
        {
            ctx.terminal.showJson->beginArray("protocols");
            ctx.terminal.showJson->end();
        }
        else
        {
            ctx.terminal.controller.print("\r\n*** IP Routing is NSF aware ***\r\n");
        }
        return true;
    }

    const bool atTop = !ctx.ctx || ctx.ctxRegistry == config::registryIdV<config::GlobalRegistry>;
    if (atTop && definesEmptyState(show::Node(*formats, *root)))
    {
        show::none::Stat none;
        show::ShowContext values = show::ShowContext::ofStat(none);
        show::runShow(ctx, formatHash, values, words, typedValues);
        return true;
    }

    featureUnavailable(ctx);
    return true;
}
}
