// OspfInterfaceBase.cpp

#include <VirtualRouter.h>

#include "OspfInterfaceBase.h"
#include "ospf/OspfProcess.h"
#include "ospf/ospfv2/transmission/PacketDispatcherV2.h"
#include "ospf/ospfv3/transmission/PacketDispatcherV3.h"
#include "ospf/area/Area.h"
#include "ospf/area/IntraOriginator.h"
#include "ospf/OspfTypes.hpp"
#include "ospf/interface/OspfInterface.h"
#include "interface/Interface.h"
#include "registry/config/router/OspfRegistry.h"
#include "registry/show/stats/ospf/OspfShow.h"

namespace routing::ospf
{
template <typename T>
OspfInterfaceBase::OspfInterfaceBase(OspfProcess& proc, const OspfInterfaceId& id, const T& cfgs)
    : area(proc.insureArea(id.area)),
      id(id),
      interfaceId(id.interfaceId),
      process(proc),
      graceManager(*this),
      dispatcher(proc.isV3
          ? *static_cast<PacketDispatcher*>(new PacketDispatcherV3(*this))
          : *static_cast<PacketDispatcher*>(new PacketDispatcherV2(*this))),
      tmgr(*this, proc.scheduler.ref()),
      ntable(*this, tmgr),
      flags(area.flags),
      lsaFlags(area.flags),
      globalConfigsBase([&cfgs]() -> config::OspfGlobalInterfaceBaseRegistry& {
          if constexpr (std::is_same_v<T, config::OspfVirtualLinkRegistry>)
              return cfgs.template get<&config::OspfVirtualLinkRegistry::GLOBAL_BASE>().get();
          else if constexpr (std::is_same_v<T, config::OspfGlobalInterfaceRegistry>)
              return cfgs.template get<&config::OspfGlobalInterfaceRegistry::GLOBAL_BASE>().get();
      }()),
      configsBase([&cfgs]() -> config::OspfInterfaceBaseRegistry& {
          if constexpr (std::is_same_v<T, config::OspfVirtualLinkRegistry>)
              return cfgs.template get<&config::OspfVirtualLinkRegistry::BASE>().get();
          else if constexpr (std::is_same_v<T, config::OspfGlobalInterfaceRegistry>)
              return cfgs.template get<&config::OspfGlobalInterfaceRegistry::BASE>().get().template get<&config::OspfInterfaceRegistry::BASE>().get();
      }())
{}

OspfInterfaceBase::~OspfInterfaceBase()
{
    // Tear down all neighbors and expire originated LSAs
    tmgr.stopHello();

    ntable.forEach([this](uint32_t, Neighbor& nbr) {
        tmgr.cancelRetransmissionTimers(nbr);
        tmgr.cancleInactiveTimer(nbr);
    });

    updateOriginations();

    // Retired, not deleted: a show that found it may still be reading it.
    if (statRow) utils::RCU::retireObject(statRow);
    statRow = nullptr;

    delete &dispatcher;
}

void OspfInterfaceBase::createStatRow()
{
    statRow = new ::show::ospf::Interface(*this);
}

void OspfInterfaceBase::enqueueSyncTimers()
{
    getScheduler().post([this] {
        syncTimers();
    });
}

void OspfInterfaceBase::enqueueSyncDigestKey()
{
    getScheduler().post([this] {
        syncDigestKey();
    });
}

void OspfInterfaceBase::syncDigestKey()
{
    std::optional<config::OspfMessageDigestKey> digest = globalConfigsBase.get<&config::OspfGlobalInterfaceBaseRegistry::MESSAGE_DIGEST_KEYS>().back();
    if (digest.has_value())
    {
        priv.authKey = utils::read<__uint128_t>(
            reinterpret_cast<const uint8_t*>(digest.value().digest.value.data()),
            digest.value().digest.value.size()
        );
        priv.authKeyId = digest.value().keyId;
    }
    else
    {
        priv.authKey.reset();
        priv.authKeyId.reset();
    }
}

void OspfInterfaceBase::syncConfigs()
{
    opaqueEnabled.store(true, std::memory_order_release);
    syncTimers();
}

void OspfInterfaceBase::syncTimers()
{
    // `ip ospf hello/dead-interval` lives on the global-interface registry and
    // overrides the version-specific base value when present.
    auto globalHello = globalConfigsBase.template get<&config::OspfGlobalInterfaceBaseRegistry::HELLO_INTERVAL>();
    auto globalDead = globalConfigsBase.template get<&config::OspfGlobalInterfaceBaseRegistry::DEAD_INTERVAL>();
    auto baseHello = configsBase.get<&config::OspfInterfaceBaseRegistry::HELLO_INTERVAL>();
    auto baseDead = configsBase.get<&config::OspfInterfaceBaseRegistry::DEAD_INTERVAL>();
    auto helloMultiplier = configsBase.get<&config::OspfInterfaceBaseRegistry::HELLO_MULTIPLIER>();

    std::optional<uint16_t> helloOverride;
    if (globalHello.hasValue()) helloOverride = globalHello.load();
    else if (baseHello.hasValue()) helloOverride = baseHello.load();

    std::optional<uint16_t> deadOverride;
    if (globalDead.hasValue()) deadOverride = globalDead.load();
    else if (baseDead.hasValue()) deadOverride = baseDead.load();

    if (helloMultiplier.hasValue())
    {
        priv.helloTime = std::chrono::seconds(1) / helloMultiplier.load();
        priv.deadTime = std::chrono::seconds(1);
        return;
    }

    uint16_t ht;
    if (helloOverride.has_value())
    {
        ht = *helloOverride;
    }
    else
    {
        auto net = getNetworkType();
        if (net == config::OspfNetworkType::NON_BROADCAST || net == config::OspfNetworkType::POINT_TO_MULTIPOINT_BROADCAST || net == config::OspfNetworkType::POINT_TO_MULTIPOINT)
            ht = OSPF_MU_HELLO_TIME;
        else
            ht = OSPF_HELLO_TIME;
    }

    const uint16_t dt = deadOverride.has_value() ? *deadOverride : static_cast<uint16_t>(ht * 4);

    priv.helloTime = std::chrono::seconds(ht);
    priv.deadTime = std::chrono::seconds(dt);
}
void OspfInterfaceBase::updateOriginations()
{
    area.originator.updateInterface(interfaceId) ;
}

void OspfInterfaceBase::flushNeighborLsas(Neighbor& nbr)
{
    area.flushNeighborLsas(nbr.routerID);
}

void OspfInterfaceBase::resetNeighbors()
{
    ntable.resetNeighbors();
}

void OspfInterfaceBase::handleGraceLsaReceived(uint32_t advertisingRouter, const GraceLsaTlv& tlv)
{
    Neighbor* nbr = ntable.lookup(advertisingRouter);
    if (!nbr) return;

    nbr->helperDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(tlv.gracePeriodSeconds);
    nbr->helpingRestart.store(true, std::memory_order_release);
}

bool OspfInterfaceBase::compareLSASummary(const LsaHeader& hdr, const LsaKey& key) const
{
    return area.compareLSASummary(hdr, key);
}

template <typename Policy>
std::optional<Area::Result> OspfInterfaceBase::processLsa(IncomingLsaContext& ctx, LsaBody& body)
{
    return area.processLsa<Policy>(ctx, body);
}

template std::optional<Area::Result> OspfInterfaceBase::processLsa<PolicyV2>(IncomingLsaContext&, LsaBody&);
template std::optional<Area::Result> OspfInterfaceBase::processLsa<PolicyV3>(IncomingLsaContext&, LsaBody&);

void OspfInterfaceBase::runAreaDCIntegrityScan()
{
    area.runDCIntegrityScan();
}

void OspfInterfaceBase::beginGracefulRestart(uint32_t gracePeriodSeconds, GraceRestartReason reason)
{
    graceDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(gracePeriodSeconds);
    gracefulRestartInProgress.store(true, std::memory_order_release);
    graceManager.originateGraceLsa(gracePeriodSeconds, reason);
}

void OspfInterfaceBase::endGracefulRestart()
{
    gracefulRestartInProgress.store(false, std::memory_order_release);
    graceManager.flushGraceLsa();
}

const LsdbTable& OspfInterfaceBase::getLsdb() const
{
    return area.lsdb;
}

const config::OspfRegistry& OspfInterfaceBase::getProcessConfigs() const
{
    return process.configs;
}

const config::OspfAreaRegistry& OspfInterfaceBase::getAreaConfigs() const
{
    return area.configs;
}

core::ProcessQueue& OspfInterfaceBase::getScheduler() const
{
    return area.process.scheduler;
}

template OspfInterfaceBase::OspfInterfaceBase(OspfProcess& proc, const OspfInterfaceId& id, const config::OspfVirtualLinkRegistry& cfgs);
template OspfInterfaceBase::OspfInterfaceBase(OspfProcess& proc, const OspfInterfaceId& id, const config::OspfGlobalInterfaceRegistry& cfgs);
} // namespace routing::ospf
