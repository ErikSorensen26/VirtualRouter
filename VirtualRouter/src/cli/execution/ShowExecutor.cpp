// ShowExecutor.cpp

#include "ShowExecutor.hpp"

#include <arpa/inet.h>

#include <algorithm>
#include <cctype>
#include <iterator>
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
#include "registry/show/global/VersionShow.h"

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

// True when the stat of Registry's context is spelled for @p formatHash.
template <typename Registry>
bool statServesFormat(uint32_t formatHash)
{
    if constexpr (config::hasFieldsV<Registry>)
    {
        if constexpr (requires { typename Registry::ContextType; })
        {
            using D = typename Registry::ContextType;
            if constexpr (show::HasStat<D>)
            {
                if constexpr (show::IsStat<show::StatType<D>>) return show::statServes<show::StatType<D>>(formatHash);
            }
        }
    }
    return false;
}
}

namespace cli::execution
{
bool refuseUnservedArgument(cli::Context& ctx, uint32_t formatHash)
{
    const auto& typed = ctx.terminal.typedWords;

    bool unserved = ctx.terminal.showNamedArgument;
    if (!unserved && !typed.empty())
    {
        static constexpr uint32_t databases[] = {
            ::utils::tokenHash("ospf-database"), ::utils::tokenHash("ospf-database-router"),
            ::utils::tokenHash("ospf-database-network"), ::utils::tokenHash("ospf-database-summary"),
            ::utils::tokenHash("ospf-database-asbr-summary"), ::utils::tokenHash("ospf-database-external"),
            ::utils::tokenHash("ospf-database-nssa-external")};
        in_addr parsed{};
        unserved = std::find(std::begin(databases), std::end(databases), formatHash) != std::end(databases) &&
                   inet_pton(AF_INET, typed.back().c_str(), &parsed) == 1;
    }
    if (!unserved) return false;

    std::string line;
    for (const std::string& w : typed) line += (line.empty() ? "" : " ") + w;
    ctx.terminal.showUnavailable = true;
    ctx.terminal.controller.print("\r\n% '" + line + "' is not supported by this router\r\n");
    return true;
}

// A show for a feature this router does not have: the text says so, and the session notes it for an API front end.
static void featureUnavailable(cli::Context& ctx)
{
    ctx.terminal.showUnavailable = true;
    ctx.terminal.controller.print("\r\n% That feature is not available on this router\r\n");
}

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

    // The scope may hold the subjects instead of being one.
    if (!ok)
    {
        config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
        {
            if (ok) return;
            ok = tryShowBelow<typename Entry::type>(ctx, formatHash, words);
        });
    }

    bool servedByAProtocol = false;
    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        servedByAProtocol = servedByAProtocol || statServesFormat<typename Entry::type>(formatHash);
    });

    const bool atTop = !ctx.ctx || ctx.ctxRegistry == config::registryIdV<config::GlobalRegistry>;
    if (!ok && !atTop)
    {
        const auto& typed = ctx.terminal.typedWords;
        const bool namesProcess = std::any_of(typed.begin(), typed.end(), [](const std::string& w) {
            return !w.empty() && std::all_of(w.begin(), w.end(), [](unsigned char c) { return std::isdigit(c); });
        });
        if (servedByAProtocol && !namesProcess)
        {
            // An API client gets the empty document, which already says there is nothing.
            if (!ctx.terminal.showJson) ctx.terminal.controller.print("\r\n% Nothing is configured to show\r\n");
            ok = true;
        }
        else if (!servedByAProtocol)
        {
            featureUnavailable(ctx);
            ok = true;
        }
    }

    // `show ip protocols` lists whatever protocols exist; with none configured it prints only its header, as a router does.
    if (!ok && servedByAProtocol && formatHash == ::utils::tokenHash("ip-protocols"))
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
        ok = true;
    }

    if (!ok && !servedByAProtocol && atTop)
    {
        // A format that defines an empty state prints it; one that does not would print only its labels, so it says so.
        if (definesEmptyState(show::Node(*formats, *root)))
        {
            show::none::Stat none(ctx.terminal.engine.global);
            show::ShowContext values = show::ShowContext::ofStat(none);
            action::runShow(ctx, formatHash, values, words);
        }
        else
        {
            featureUnavailable(ctx);
        }
        ok = true;
    }

    return ok;
}
}
