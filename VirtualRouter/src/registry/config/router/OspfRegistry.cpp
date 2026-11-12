// OspfRegistry.cpp

#include "OspfRegistry.h"

#include "ospf/OspfProcess.h"
#include "ospf/area/Area.h"
#include "Global.h"
#include "VirtualRouter.h"

namespace config
{
consteval { config::defineHooks<config::OspfAreaRegistry>(); }
consteval { config::defineHooks<config::OspfRegistry>(); }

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
        .IPV4_INSTANCES = withCb<
            [](core::Global& global, config::OspfRegistry* reg, const std::string& key)
            {
                core::VirtualRouter* vrf = global.getRoutingInstance(key);
                if (reg)
                {
                    vrf->addOspfv3(
                        *reg, reg->resolveParent<OspfRegistry>()->get<&config::OspfRegistry::PROCESS_ID>().load(),
                        types::AddressFamily::IPv4);
                }
                else
                {
                    vrf->removeOspfv3(
                        reg->resolveParent<OspfRegistry>()->get<&config::OspfRegistry::PROCESS_ID>().load(),
                        types::AddressFamily::IPv4);
                }
            }
        >(),
        .IPV6_INSTANCES = withCb<
            [](core::Global& global, config::OspfRegistry* reg, const std::string& key)
            {
                core::VirtualRouter* vrf = global.getRoutingInstance(key);
                if (reg)
                {
                    vrf->addOspfv3(
                        *reg, reg->resolveParent<OspfRegistry>()->get<&config::OspfRegistry::PROCESS_ID>().load(),
                        types::AddressFamily::IPv6);
                }
                else
                {
                    vrf->removeOspfv3(
                        reg->resolveParent<OspfRegistry>()->get<&config::OspfRegistry::PROCESS_ID>().load(),
                        types::AddressFamily::IPv6);
                }
            }
        >(),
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
        .IPV4_INSTANCES = withVb<
            [](core::Global& global, std::string& key)
            {
                if (global.getRoutingInstance(key))
                    return true;
                // TODO add warning
                return false;
            }
        >(),
        .IPV6_INSTANCES = withVb<
            [](core::Global& global, std::string& key)
            {
                if (global.getRoutingInstance(key))
                    return true;
                // TODO add warning
                return false;
            }
        >(),
    };
    return &vb;
}

}
