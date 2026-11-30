// OspfInterfaceRegistry.cpp

#include "registry/config/router/OspfInterfaceRegistry.h"

#include "routing/ospf/interface/OspfInterface.h"
#include "routing/ospf/area/Area.h"
#include "routing/ospf/OspfProcess.h"

namespace config
{
consteval { config::defineHooks<config::OspfInterfaceBaseRegistry>(); }
consteval { config::defineHooks<config::OspfInterfaceRegistry>(); }
consteval { config::defineHooks<config::OspfGlobalInterfaceBaseRegistry>(); }
consteval { config::defineHooks<config::OspfGlobalInterfaceRegistry>(); }
consteval { config::defineHooks<config::OspfInterfaceAfRegistry>(); }
consteval { config::defineHooks<config::OspfVirtualLinkRegistry>(); }

template <>
const void* Registry<config::OspfInterfaceBaseRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::OspfInterfaceBaseRegistry>() :] cb = {
        .DEAD_INTERVAL = withCb<
            [](routing::ospf::OspfInterfaceBase& iface, uint16_t* dead)
            {
                iface.enqueueSyncTimers();
            }
        >(),
        .HELLO_INTERVAL = withCb<
            [](routing::ospf::OspfInterfaceBase& iface, uint16_t* hello)
            {
                iface.enqueueSyncTimers();
            }
        >(),
        .HELLO_MULTIPLIER = withCb<
            [](routing::ospf::OspfInterfaceBase& iface, uint8_t* multiplier)
            {
                iface.enqueueSyncTimers();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::OspfInterfaceRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::OspfInterfaceRegistry>() :] cb = {
        .COST = withCb<
            [](routing::ospf::OspfInterface& iface, uint16_t* cost)
            {
                iface.enqueueSyncCost();
            }
        >(),
        .DEMAND_CIRCUIT = withCb<
            [](routing::ospf::OspfInterface& iface, bool& demand)
            {
                iface.enqueueSyncDemandCircuit();
            }
        >(),
        .DEMAND_CIRCUIT_IGNORE = withCb<
            [](routing::ospf::OspfInterface& iface, bool& ignore)
            {
                iface.enqueueSyncDemandCircuit();
            }
        >(),
        .FLOOD_REDUCTION = withCb<
            [](routing::ospf::OspfInterface& iface, bool& reduce)
            {
                iface.enqueueSyncDemandCircuit();
            }
        >(),
        .NEIGHBOR = withCb<
            [](routing::ospf::OspfInterface& iface, OspfNeighbor& nbr, bool add)
            {
                iface.enqueueSyncUnicastNeighbors();
            }
        >(),
        .NETWORK = withCb<
            [](routing::ospf::OspfInterface& iface, OspfNetworkType& ntype)
            {
                iface.enqueueSyncNetworkType(ntype);
            }
        >(),
        .PRIORITY = withCb<
            [](routing::ospf::OspfInterface& iface, uint8_t& priority)
            {
                iface.enqueueSyncPriority();
            }
        >(),
        .PASSIVE = withCb<
            [](routing::ospf::OspfInterface& iface, bool& passive)
            {
                iface.enqueueSyncPassive(passive);
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::OspfGlobalInterfaceBaseRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::OspfGlobalInterfaceBaseRegistry>() :] cb = {
        .DEAD_INTERVAL = withCb<[](routing::ospf::OspfInterfaceBase& iface, uint16_t*) { iface.enqueueSyncTimers(); }>(),
        .HELLO_INTERVAL = withCb<[](routing::ospf::OspfInterfaceBase& iface, uint16_t*) { iface.enqueueSyncTimers(); }>(),
        .MESSAGE_DIGEST_KEYS = withCb<
            [](routing::ospf::OspfInterfaceBase& iface, OspfMessageDigestKey&, bool)
            {
                iface.enqueueSyncDigestKey();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::OspfGlobalInterfaceRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::OspfGlobalInterfaceRegistry>() :] cb = {
        .AREA_ID = withCb<
            [](routing::ospf::OspfInterface& iface, uint32_t* area)
            {
                // The area can arrive after the ospfv3 interface was first
                // created; move the interface instead of leaving it in the
                // backbone, which would leak area-scoped LSAs across areas.
                iface.enqueueSyncArea();
            }
        >(),
        .PREFIX_SUPPRESSION = withCb<
            [](routing::ospf::OspfInterface& iface, bool& suppress)
            {
                iface.enqueueSyncPrefixSuppression();
            }
        >(),
    };
    return &cb;
}

}
