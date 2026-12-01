// RouteManager.cpp

#include <VirtualRouter.h>

#include "RouteManager.h"
#include "Eigrp.h"
#include "eigrp/interface/EigrpInterface.h"
#include "routing/RoutingTable.h"
#include "interface/Interface.h"
#include "registry/config/router/EigrpRegistry.h"

namespace routing::eigrp
{
RouteManager::RouteManager(Eigrp& process)
    : process(process), rib(process.routingInstance->getRib())
{
    af = process.addressFamily;
    as = process.asNumber;
}

void RouteManager::withdrawRoute(const types::IPPrefix withdraw)
{
    if (af == types::AddressFamily::IPv4)
    {
        rib.removeRoute<uint32_t>(withdraw.v4(), withdraw.prefixLength, core::RouteSource::EIGRP_INTERNAL, as);
        rib.removeRoute<uint32_t>(withdraw.v4(), withdraw.prefixLength, core::RouteSource::EIGRP_EXTERNAL, as);
    }
    else
    {
        rib.removeRoute<__uint128_t>(withdraw.v6(), withdraw.prefixLength, core::RouteSource::EIGRP_INTERNAL, as);
        rib.removeRoute<__uint128_t>(withdraw.v6(), withdraw.prefixLength, core::RouteSource::EIGRP_EXTERNAL, as);
    }
}

void RouteManager::synchronizeRoutes(const std::vector<TopologyEntry*>& entries)
{
    uint8_t scale = process.getConfigs().get<&config::EigrpRegistry::RIB_SCALE>().load();

    std::vector<const RouteInfo*> changedRoutes;

    for (auto* entry : entries)
        if (auto r = syncEntry(entry, scale); r)
            changedRoutes.push_back(r);

    if (!changedRoutes.empty())
        process.broadcastRouteChanges(changedRoutes);
}

void RouteManager::synchronizeRoute(TopologyEntry& entry)
{
    uint8_t scale = process.getConfigs().get<&config::EigrpRegistry::RIB_SCALE>().load();
    if (auto r = syncEntry(&entry, scale); r)
        process.broadcastRouteChanges({r});
}

const RouteInfo* RouteManager::syncEntry(TopologyEntry* entry, uint8_t scale)
{
    if (!entry) return nullptr;

    const RouteInfo* best = af == types::AddressFamily::IPv4
        ? syncRoute<uint32_t>(entry, scale)
        : syncRoute<__uint128_t>(entry, scale);

    if (!best)
    {
        entry->advertised.reset();
        return nullptr;
    }
    return entry->recordAdvertisement(best->routeInfo) ? best : nullptr;
}
} // namespace routing::eigrp
