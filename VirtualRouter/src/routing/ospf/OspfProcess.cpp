// OspfProcess.cpp

#include "registry/show/stats/ospf/OspfShow.h"
#include <Global.h>
#include <VirtualRouter.h>
#include "registry/config/global/GlobalRegistry.h"
#include <ControlScheduler.h>
#include <RCU.hpp>

#include "OspfProcess.h"
#include "area/Area.h"
#include "area/IntraOriginator.h"
#include "registry/config/FieldAccessor.hpp"
#include "interface/OspfInterface.h"
#include "interface/Interface.h"
#include "interface/OspfInterfaceBase.h"
#include "ospfv2/transmission/PacketDispatcherV2.h"
#include "ospfv3/transmission/PacketDispatcherV3.h"
#include "packet/headers/Ospfv2Header.hpp"
#include "packet/headers/Ospfv3Header.hpp"
#include "registry/config/router/OspfRegistry.h"

namespace routing::ospf
{
OspfProcess::OspfProcess(config::OspfRegistry& reg, bool isV3, uint16_t procId, types::AddressFamily af, core::VirtualRouter* vrf)
    : isV3(isV3),
      procId(procId),
      af(af),
      stat(*this, reg),
      routingInstance(*vrf),
      rib(*this),
      scheduler(vrf->getControlScheduler().create()),
      interOriginator(*this),
      externalOriginator(*this),
      externalRouteManager(*this),
      ifaceMgr(*this),
      configs(reg),
      priv(*this)
{
    configs.context().set(this);
    calculateRID();

    // Subscribe to interface lifecycle events so the interface list stays
    auto& ifMgr = vrf->getInterfaceManager();

    if (!isV3)
    {
        auto postRefresh = [](void* ctx, interface::Interface&) {
            auto* p = static_cast<OspfProcess*>(ctx);
            p->scheduler.post([p]{ p->ifaceMgr.refreshInterfaceList(); });
        };
        priv.ifUpId   = ifMgr.subscribe(interface::StateChange::IF_READY, this, postRefresh);
        priv.ifDownId = ifMgr.subscribe(interface::StateChange::IF_DOWN,  this, postRefresh);

        auto postRefreshV4 = [](void* ctx, interface::Interface&, const types::IPPrefix&) {
            auto* p = static_cast<OspfProcess*>(ctx);
            p->scheduler.post([p]{ p->ifaceMgr.refreshInterfaceList(); });
        };
        priv.ipReadyId = ifMgr.subscribe(interface::IPEvent::IPV4_READY, this, postRefreshV4);
        priv.ipDelId   = ifMgr.subscribe(interface::IPEvent::IPV4_DEL,   this, postRefreshV4);
    }
    else
    {
        auto onIfUp = [](void* ctx, interface::Interface& iface) {
            auto* p = static_cast<OspfProcess*>(ctx);
            p->scheduler.post([p, &iface]{ p->ifaceMgr.addInterface(iface); });
        };
        auto onIfDown = [](void* ctx, interface::Interface& iface) {
            auto* p = static_cast<OspfProcess*>(ctx);
            p->scheduler.post([p, &iface]{ p->ifaceMgr.removeInterface(iface); });
        };
        priv.ifUpId   = ifMgr.subscribe(interface::StateChange::IF_READY, this, onIfUp);
        priv.ifDownId = ifMgr.subscribe(interface::StateChange::IF_DOWN,  this, onIfDown);

        auto onIpReadyV6 = [](void* ctx, interface::Interface& iface, const types::IPPrefix&) {
            auto* p = static_cast<OspfProcess*>(ctx);
            p->scheduler.post([p, &iface]{ p->ifaceMgr.addInterface(iface); });
        };
        auto onIpDelV6 = [](void* ctx, interface::Interface& iface, const types::IPPrefix&) {
            auto* p = static_cast<OspfProcess*>(ctx);
            p->scheduler.post([p, &iface]{ p->ifaceMgr.removeInterface(iface); });
        };
        priv.ipReadyId = ifMgr.subscribe(interface::IPEvent::IPV6_LL_READY, this, onIpReadyV6);
        priv.ipDelId   = ifMgr.subscribe(interface::IPEvent::IPV6_LL_DEL,   this, onIpDelV6);
    }
}

OspfProcess::Private::Private(OspfProcess& proc)
    : process(proc)
{}

OspfProcess::~OspfProcess()
{
    // Unsubscribe before the scheduler and interface state tear down.
    auto& ifMgr = routingInstance.getInterfaceManager();
    ifMgr.unsubscribe(interface::InterfaceManager::StateEventMgr::Id{priv.ifUpId});
    ifMgr.unsubscribe(interface::InterfaceManager::StateEventMgr::Id{priv.ifDownId});
    if (!isV3)
    {
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipReadyId});
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipDelId});
    }
    else
    {
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipReadyId});
        ifMgr.unsubscribe(interface::InterfaceManager::IPEventMgr::Id{priv.ipDelId});
    }

    // Areas outlive this body but their timers touch state deactivateAll() tears down, so cancel them (Area::scheduler refs aren't reached by scheduler.release()) now.
    for (auto& [id, area] : priv.areas)
    {
        area.originContext.cancelAllTimers();
        area.scheduler.release();
    }

    scheduler.release();

    ifaceMgr.deactivateAll();
}

void OspfProcess::enqueueReset()
{
    scheduler.post([this] {
        for (auto& [id, area] : priv.areas)
            area.reset();
    });
}

void OspfProcess::beginGracefulRestart(uint32_t gracePeriodSeconds, GraceRestartReason reason)
{
    scheduler.post([this, gracePeriodSeconds, reason] {
        ifaceMgr.forEach([&](OspfInterfaceId, OspfInterfaceBase& iface) {
            iface.beginGracefulRestart(gracePeriodSeconds, reason);
        });
    });
}

void OspfProcess::endGracefulRestart()
{
    scheduler.post([this] {
        ifaceMgr.forEach([&](OspfInterfaceId, OspfInterfaceBase& iface) {
            iface.endGracefulRestart();
        });
    });
}

void OspfProcess::enqueueSyncNeighbor()
{
    scheduler.post([this] {
        ifaceMgr.syncNeighbors();
    });
}

void OspfProcess::enqueueSyncNetworks()
{
    if (routingInstance.getGlobal().isConfigLoading())
    {
        pendingConfigSync.store(true, std::memory_order_release);
        return;
    }

    scheduler.post([this] {
        ifaceMgr.refreshInterfaceList();
    });
}

void OspfProcess::flushConfigSyncs()
{
    if (isV3)
    {
        scheduler.post([this] { ifaceMgr.syncOspfV3Interfaces(); });
        return;
    }

    if (pendingConfigSync.exchange(false, std::memory_order_acq_rel))
        enqueueSyncNetworks();
}

void OspfProcess::enqueueSetPassive(const ::interface::InterfaceKey& key, bool passive)
{
    scheduler.post([this, key, passive] {
        ifaceMgr.forEach([&](OspfInterfaceId, OspfInterfaceBase& base)
        {
            auto* iface = dynamic_cast<OspfInterface*>(&base);
            if (!iface || !iface->getTransmitInterface()) return false;
            if (iface->getTransmitInterface()->configs.key == key)
            {
                iface->setPassive(passive);
                return true;
            }
            return false;
        });
    });
}

void OspfProcess::enqueueSyncSummaries()
{
    scheduler.post([this] {
        externalOriginator.syncSummaryConfig();
    });
}

bool OspfProcess::calculateRID()
{
    uint32_t rid;
    bool calculated = routingInstance.calculateRID(rid);
    priv.rid.store(rid, std::memory_order_release);
    return calculated;
}

Area* OspfProcess::getArea(uint32_t areaId)
{
    auto it = priv.areas.find(areaId);
    if (it == priv.areas.end()) return nullptr;
    return &it->second;
}

OriginatorContext* OspfProcess::getOriginCtx(uint32_t areaId)
{
    if (Area* area = getArea(areaId); area)
        return &area->originContext;
    return nullptr;
}

Area& OspfProcess::insureArea(uint32_t areaId)
{
    if (!priv.areas.contains(areaId))
    {
        priv.areas.try_emplace(areaId, *this, areaId);
        setABR(priv.areas.size() > 1 && priv.areas.contains(0));

        // The Area constructor runs before the area is registered, so
        // isABR() was still false there. Now that it is visible, emit the
        // type-dependent defaults (NSSA/stub) and its initial LSAs.
        Area& area = priv.areas.at(areaId);
        if (area.getType() != config::OspfAreaType::NORMAL)
            area.refreshOriginations();
        // `area ... range` lines may have been read before this Area object
        // existed; load them now so the aggregate is originated.
        area.enqueueSyncRanges();
    }
    return priv.areas.at(areaId);
}

void OspfProcess::removeArea(uint32_t areaId)
{
    if (!priv.areas.contains(areaId)) return;

    // A non-backbone area's range summaries live in the backbone, so removing the area does not take them with it.
    if (areaId != 0 && priv.areas.contains(0))
    {
        Area& area = priv.areas.at(areaId);
        for (const auto& prefix : area.getRanges())
            area.suppressInterAreaPrefix(prefix);
    }

    priv.areas.erase(areaId);
    setABR(priv.areas.size() > 1 && priv.areas.contains(0));
}

size_t OspfProcess::areaSize() const
{
    return priv.areas.size();
}

void OspfProcess::setASBR(bool val)
{
    bool current = priv.asbr;
    if (current == val) return;

    priv.asbr = val;

    // Refresh default routes
    for (auto& [id, area] : priv.areas)
    {
        area.originator.fullRefresh();
    }
}

void OspfProcess::setABR(bool val)
{
    bool current = priv.abr;
    if (current == val) return;

    priv.abr = val;

    // Refresh ranges
    for (auto& [id, area] : priv.areas)
        area.syncRangeSuppression(area.getRanges(), true);

    if (val)
    {
        // The ABR role decides whether a stub/NSSA area gets its injected
        // default. Interfaces (and therefore areas) are created in arbitrary
        // order, so refresh every area when this flips true rather than
        // relying on the non-normal area being created last.
        for (auto& [id, area] : priv.areas)
            area.refreshOriginations();
    }
}

bool OspfProcess::isASBR() const
{
    return priv.asbr;
}

bool OspfProcess::isABR() const
{
    return priv.abr;
}

uint32_t OspfProcess::getRouterId() const
{
    const auto id = configs.get<&config::OspfRegistry::ROUTER_ID>();
    if (id.hasValue()) return id.load();
    return priv.rid.load(std::memory_order_relaxed);
}

void OspfProcess::handleIncomingPacket(uint32_t ospfIfaceId, uint32_t areaId,
                                        std::shared_ptr<std::vector<uint8_t>> packetCopy,
                                        size_t ospfOffset, size_t trailSize,
                                        std::array<uint8_t, 16> neighborIp, bool multicast)
{
    scheduler.post([this, ospfIfaceId, areaId, packetCopy = std::move(packetCopy), ospfOffset, trailSize, neighborIp, multicast]
    {
        OspfInterfaceBase* target = nullptr;
        ifaceMgr.forEach([&](const OspfInterfaceId& id, OspfInterfaceBase& iface) -> bool {
            if (id.interfaceId == ospfIfaceId && id.area == areaId)
            {
                target = &iface;
                return true;
            }
            return false;
        });
        if (!target && areaId == 0)
        {
            // A virtual link's Hellos/DBDs are unicast to the transit
            // interface but carry the backbone area ID. Route them to the
            // virtual link whose remote endpoint is the OSPF sender and
            // whose transit area is the receiving interface's area.
            uint8_t* raw = packetCopy->data();
            uint32_t senderRid = 0;
            if (isV3)
            {
                packet::Ospfv3Header h;
                h.setBuffer(raw + ospfOffset);
                senderRid = h.getRouterID();
            }
            else
            {
                packet::Ospfv2Header h;
                h.setBuffer(raw + ospfOffset);
                senderRid = h.getRouterID();
            }

            uint32_t recvArea = 0;
            bool haveRecvArea = false;
            ifaceMgr.forEach([&](const OspfInterfaceId& id, OspfInterfaceBase&) -> bool {
                if (id.interfaceId == ospfIfaceId)
                {
                    recvArea = id.area;
                    haveRecvArea = true;
                    return true;
                }
                return false;
            });

            if (haveRecvArea)
                if (auto* vl = const_cast<VirtualLink*>(ifaceMgr.getVirtualLink(senderRid));
                    vl && vl->transitAreaId == recvArea)
                    target = vl;
        }
        if (!target) return; // not ours: no matching interface on this process

        uint8_t* buf = packetCopy->data();

        if (isV3)
        {
            packet::Ospfv3Header hdr;
            hdr.setBuffer(buf + ospfOffset);
            if (trailSize != 0) hdr.setTrail(buf + ospfOffset + packet::Ospfv3Header::fixedSize, trailSize);
            static_cast<PacketDispatcherV3&>(target->dispatcher).handleIncoming(hdr, neighborIp.data(), multicast, buf);
        }
        else
        {
            packet::Ospfv2Header hdr;
            hdr.setBuffer(buf + ospfOffset);
            if (trailSize != 0) hdr.setTrail(buf + ospfOffset + packet::Ospfv2Header::fixedSize, trailSize);
            static_cast<PacketDispatcherV2&>(target->dispatcher).handleIncoming(hdr, neighborIp.data(), multicast);
        }
    });
}
} // namespace routing::ospf
