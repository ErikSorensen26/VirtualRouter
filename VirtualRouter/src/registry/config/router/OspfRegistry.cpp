// OspfRegistry.cpp

#include "registry/config/router/OspfRegistry.h"

#include "routing/ospf/OspfProcess.h"
#include "routing/ospf/area/Area.h"
#include "core/Global.h"
#include "core/VirtualRouter.h"

namespace config
{
consteval { config::defineHooks<config::OspfAreaRegistry>(); }
consteval { config::defineHooks<config::OspfRegistry>(); }

namespace
{
// Adds or removes the named VRF's instance of one address family.
template <types::AddressFamily FAMILY>
constexpr auto instanceChanged = [](routing::ospf::Ospfv3Instance& instance, config::OspfRegistry* reg, const std::string& key)
{
    core::VirtualRouter* vrf = instance.routingInstance.getGlobal().getRoutingInstance(key);
    if (reg)
    {
        // The AF instance is a child registry: carry the parent's `router-id` down, or the process advertises 0.0.0.0.
        auto& parent = *reg->resolveParent<OspfRegistry>();
        auto parentRid = parent.get<&config::OspfRegistry::ROUTER_ID>();
        if (parentRid.hasValue() && !reg->get<&config::OspfRegistry::ROUTER_ID>().hasValue())
            reg->get<&config::OspfRegistry::ROUTER_ID>().set(parentRid.load());
        vrf->addOspfv3(
            *reg, parent.get<&config::OspfRegistry::PROCESS_ID>().load(),
            FAMILY);
    }
    else
    {
        vrf->removeOspfv3(
            reg->resolveParent<OspfRegistry>()->get<&config::OspfRegistry::PROCESS_ID>().load(),
            FAMILY);
    }
};

// An instance may only name a VRF that exists.
constexpr auto vrfExists = [](routing::ospf::Ospfv3Instance& instance, std::string& key)
{
    if (instance.routingInstance.getGlobal().getRoutingInstance(key))
        return true;
    // TODO add warning
    return false;
};
}

template <>
const void* Registry<config::OspfAreaRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::OspfAreaRegistry>() :] cb = {
        .AREA_TYPE = withCb<
            [](routing::ospf::Area& area, config::OspfAreaType& newType)
            {
                area.enqueueReset(newType);
            }
        >(),
        .RANGE = withCb<
            [](routing::ospf::Area& area, OspfAreaRange&, bool)
            {
                area.enqueueSyncRanges();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::OspfRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::OspfRegistry>() :] cb = {
        .IPV4_INSTANCES = withCb<instanceChanged<types::AddressFamily::IPv4>>(),
        .IPV6_INSTANCES = withCb<instanceChanged<types::AddressFamily::IPv6>>(),
        .NETWORKS = withCb<
            [](routing::ospf::OspfProcess& base, OspfNetwork&, bool)
            {
                base.enqueueSyncNetworks();
            }
        >(),
        .NEIGHBORS = withCb<
            [](routing::ospf::OspfProcess& base, config::OspfNeighbor&, bool)
            {
                base.enqueueSyncNeighbor();
            }
        >(),
        .PASSIVE_INTERFACES = withCb<
            [](routing::ospf::OspfProcess& base, ::interface::InterfaceKey& key, bool)
            {
                base.enqueueSyncPassive(key);
            }
        >(),
        .SUMMARY_ADDRESS = withCb<
            [](routing::ospf::OspfProcess& base, OspfSummaryAddress&, bool)
            {
                base.enqueueSyncSummaries();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::OspfRegistry>::validatorsBlob()
{
    static const typename [: config::validatorsOf<^^config::OspfRegistry>() :] vb = {
        .IPV4_INSTANCES = withVb<vrfExists>(),
        .IPV6_INSTANCES = withVb<vrfExists>(),
    };
    return &vb;
}

}
