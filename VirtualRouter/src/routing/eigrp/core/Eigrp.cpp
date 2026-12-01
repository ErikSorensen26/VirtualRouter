// Eigrp.cpp

#include <algorithm>
#include <limits>
#include <AddressFamily.hpp>
#include <VirtualRouter.h>
#include <EnumBitMap.hpp>

#include "Eigrp.h"
#include "IPAddress.h"
#include "eigrp/topology/TopologyTable.h"
#include "eigrp/rtp/Neighbor.h"
#include "eigrp/interface/EigrpInterface.h"
#include "interface/Interface.h"
#include "registry/config/FieldAccessor.hpp"
#include "registry/config/router/EigrpRegistry.h"

namespace routing::eigrp
{
Eigrp::Eigrp(config::EigrpRegistry& reg, uint16_t as, types::AddressFamily af, core::VirtualRouter* vrf)
    : asNumber(as),
      addressFamily(af),
      stat(*this, reg, af, as),
      scheduler(vrf->getControlScheduler().create()),
      configs(reg),
      routingInstance(vrf),
      priv(*this),
      routeManager(*this)
{
    configs.context().set(this);
    if (!configs.get<&config::EigrpRegistry::WEIGHTS>().hasValue())
        configs.get<&config::EigrpRegistry::WEIGHTS>().set(config::EigrpWeight{1, 0, 1, 0, 0, 0});
    auto& ifMgr = vrf->getInterfaceManager();

    auto onIfUp = [](void* ctx, interface::Interface& iface) {
        auto* e = static_cast<Eigrp*>(ctx);
        e->scheduler.postAndWait([e, &iface]{ e->priv.ifaceMgr.tryCreateInterface(iface); });
    };
    auto onIfDown = [](void* ctx, interface::Interface& iface) {
        auto* e = static_cast<Eigrp*>(ctx);
        interface::InterfaceKey key = iface.configs.key;
        e->scheduler.postAndWait([e, key]{ e->priv.ifaceMgr.destroyInterface(key); });
    };

    priv.ifUpId   = ifMgr.subscribe(interface::StateChange::IF_READY, {onIfUp, this});
    priv.ifDownId = ifMgr.subscribe(interface::StateChange::IF_DOWN,  {onIfDown, this});

    if (addressFamily == types::AddressFamily::IPv4)
    {
        auto onIpReadyV4 = [](void* ctx, interface::Interface& iface, const types::IPPrefix&) {
            auto* e = static_cast<Eigrp*>(ctx);
            e->scheduler.postAndWait([e, &iface]{ e->priv.ifaceMgr.tryCreateInterface(iface); });
        };
        auto onIpDelV4 = [](void* ctx, interface::Interface& iface, const types::IPPrefix&) {
            auto* e = static_cast<Eigrp*>(ctx);
            interface::InterfaceKey key = iface.configs.key;
            e->scheduler.postAndWait([e, key]{ e->priv.ifaceMgr.destroyInterface(key); });
        };
        priv.ipReadyId = ifMgr.subscribe(interface::IPEvent::IPV4_READY, {onIpReadyV4, this});
        priv.ipDelId   = ifMgr.subscribe(interface::IPEvent::IPV4_DEL,   {onIpDelV4, this});
    }
    else
    {
        auto onIpReadyV6 = [](void* ctx, interface::Interface& iface, const types::IPPrefix&) {
            auto* e = static_cast<Eigrp*>(ctx);
            e->scheduler.postAndWait([e, &iface]{ e->priv.ifaceMgr.tryCreateInterface(iface); });
        };
        auto onIpDelV6 = [](void* ctx, interface::Interface& iface, const types::IPPrefix&) {
            auto* e = static_cast<Eigrp*>(ctx);
            interface::InterfaceKey key = iface.configs.key;
            e->scheduler.postAndWait([e, key]{ e->priv.ifaceMgr.destroyInterface(key); });
        };
        priv.ipReadyId = ifMgr.subscribe(interface::IPEvent::IPV6_LL_READY, {onIpReadyV6, this});
        priv.ipDelId   = ifMgr.subscribe(interface::IPEvent::IPV6_LL_DEL,   {onIpDelV6, this});
    }

    start();
}

Eigrp::Private::Private(Eigrp& eigrp)
    : topology(eigrp),
      ifaceMgr(eigrp),
      aggregator(eigrp)
{}

Eigrp::~Eigrp()
{
    // Unsubscribe before shutdown so no further refreshes can be posted
    auto& ifMgr = routingInstance->getInterfaceManager();
    ifMgr.unsubscribe(interface::InterfaceManager::StateEventMgr::Id{priv.ifUpId});
    ifMgr.unsubscribe(interface::InterfaceManager::StateEventMgr::Id{priv.ifDownId});
    if (addressFamily == types::AddressFamily::IPv4)
    {
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipReadyId});
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipDelId});
    }
    else
    {
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipReadyId});
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipDelId});
    }

    scheduler.release();

    priv.shutdown();

    scheduler.reset();
}

void Eigrp::enqueueSetAutoSummarization(bool enable)
{
    scheduler.post([this, enable] {
        priv.aggregator.enableAutoSummary(enable);
    });
}

void Eigrp::enqueueSetShutdown(bool shut)
{
    scheduler.post([this, shut] {
        if (shut)
            priv.shutdown();
        else
            start();
    });
}

void Eigrp::enqueueSyncTopology()
{
    scheduler.post([this] {
        priv.topology.recalculateAll();
    });
}

void Eigrp::enqueueSetUnicastNeighbor(const types::IPAddress& addr, interface::InterfaceKey* key)
{
    EigrpNeighborContext& nbr = getNeighborContext(addr);
    const bool add = key != nullptr;
    const interface::InterfaceKey previous = nbr.key;
    if (add) nbr.key = *key;

    scheduler.post([this, addr, add, previous, ifaceKey = nbr.key] {
        // The interface is not part of the neighbor's key, so it can change under one entry: leave the old one.
        if (add && !(previous == ifaceKey))
            if (EigrpInterface* old = priv.ifaceMgr.getInterface(previous))
                old->ntable.deleteNeighbor(addr, true);

        EigrpInterface* iface = priv.ifaceMgr.getInterface(ifaceKey);
        if (!iface) return;

        if (add)
            iface->ntable.createNeighbor(addr, Neighbor::Version::UNKNOWN, true);
        else
            iface->ntable.deleteNeighbor(addr, true);
    });
}

void Eigrp::enqueueSetPassive(const interface::InterfaceKey& key, bool passive)
{
    scheduler.post([this, key, passive] {
        for (auto& [ifaceKey, iface] : priv.ifaceMgr.eigrpInterfaceList)
            if (ifaceKey == key)
            {
                if (!iface.configs.get<&config::EigrpInterfaceRegistry::PASSIVE_INTERFACE>().overridden())
                    iface.setPassive(passive);
                return;
            }
    });
}

void Eigrp::enqueueSetRouterId(std::optional<uint32_t> rid)
{
    scheduler.post([this, rid] {
        if (rid.has_value())
            setRouterID(rid.value());
        else
            clearRouterID();
    });
}

void Eigrp::enqueueSetAfInterface(const interface::InterfaceKey& key, config::EigrpInterfaceRegistry* reg)
{
    scheduler.post([this, key, reg] {
        if (reg)
            priv.ifaceMgr.createInterface(key, *reg);
        else
            priv.ifaceMgr.destroyInterface(key);
    });
}

EigrpNeighborContext& Eigrp::getNeighborContext(const types::IPAddress& addr)
{
    if (auto it = nbrContext.find(addr); it != nbrContext.end())
        return it->second;
    auto [it, _] = nbrContext.try_emplace(addr, *this, addr);
    return it->second;
}

void Eigrp::eraseNeighborContext(const types::IPAddress& addr)
{
    nbrContext.erase(addr);
}

void Eigrp::broadcastRouteChanges(const std::vector<const RouteInfo*>& changedRoutes)
{
    if (changedRoutes.empty())
        return;

    for (auto& [_, iface] : priv.ifaceMgr.eigrpInterfaceList)
    {
        iface.notifyRoutingChange(changedRoutes);
    }
}

void Eigrp::handleIncomingPacket(interface::InterfaceKey ifaceKey, packet::StaticHeader& header,
                                 types::IPAddress neighborIp, bool multicast)
{
    scheduler.post([this, ifaceKey, header = std::move(header), neighborIp, multicast]
    {
        EigrpInterface* eigrpIface = priv.ifaceMgr.getInterface(ifaceKey);
        if (!eigrpIface || !header.buffer) return;
        eigrpIface->rtp.handleIncoming(header.get<packet::EigrpHeader>(), neighborIp, multicast);
    });
}

void Eigrp::start()
{
    calculateRID();

    for (auto& [key, iface] : routingInstance->getInterfaceManager().snapshot())
    {
        if (iface && !iface->shutdownFlag.load(std::memory_order_relaxed))
            priv.ifaceMgr.tryCreateInterface(*iface);
    }
}

void Eigrp::Private::shutdown()
{
    ifaceMgr.deactivateAll();
}

void Eigrp::shutdown()
{
    scheduler.post([this]{ priv.shutdown(); });
    scheduler.waitIdle();
}

void Eigrp::restart()
{
    priv.shutdown();
    start();
}

void Eigrp::runMaintenance()
{
    priv.topology.pruneStaleRoutes();
}

bool Eigrp::calculateRID()
{
    if (priv.ridStatic) return true;

    uint32_t id = routerID();
    const bool found = routingInstance->calculateRID(id);
    priv.rid.store(id, std::memory_order_relaxed);
    return found;
}

bool Eigrp::isPassive(interface::InterfaceKey key) const
{
    return configs.get<&config::EigrpRegistry::PASSIVE_INTERFACES>().contains(key);
}

std::unordered_set<types::IPAddress> Eigrp::getUnicastNeighbors(interface::InterfaceKey key) const
{
    std::unordered_set<types::IPAddress> result;
    auto nbrs = configs.get<&config::EigrpRegistry::NEIGHBOR>();
    for (const auto& [addr, nbr] : nbrs)
    {
        auto ifaceKey = nbr->get<&config::EigrpNeighborRegistry::INTERFACE>();
        if (ifaceKey.hasValue() && ifaceKey.load() == key)
            result.insert(addr);
    }
    return result;
}

void Eigrp::enableStub(bool isStub, bool advertiseConnected, bool advertiseStatic, bool advertiseSummary, bool advertiseRedistributed)
{
    if (!isStub) {
        configs.get<&config::EigrpRegistry::STUB>().unset();
        return;
    }
    types::EnumBitMap<config::EigrpStub> bm;
    bm.reset();
    if (advertiseConnected)     bm.set(config::EigrpStub::CONNECTED);
    if (advertiseStatic)        bm.set(config::EigrpStub::STATIC);
    if (advertiseSummary)       bm.set(config::EigrpStub::SUMMARY);
    if (advertiseRedistributed) bm.set(config::EigrpStub::REDISTRIBUTED);
    configs.get<&config::EigrpRegistry::STUB>().set(bm.raw());
}

void Eigrp::addGlobalNeighbor(const types::IPAddress& neighborIp, Neighbor* neighbor)
{
    allNeighbors[neighborIp] = neighbor;
}

void Eigrp::delGlobalNeighbor(const types::IPAddress& neighborIp)
{
    allNeighbors.erase(neighborIp);
}
} // namespace routing::eigrp
