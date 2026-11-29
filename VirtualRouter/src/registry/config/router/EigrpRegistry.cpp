// EigrpRegistry.cpp

#include "EigrpRegistry.h"

#include "EigrpInterfaceRegistry.h"
#include "eigrp/core/Eigrp.h"
#include "eigrp/interface/EigrpInterface.h"
#include "Global.h"
#include "VirtualRouter.h"

namespace config
{
consteval { config::defineHooks<config::EigrpRegistry>(); }
consteval { config::defineHooks<config::EigrpNeighborRegistry>(); }
consteval { config::defineHooks<config::EigrpNamedRegistry>(); }

template <>
const void* Registry<config::EigrpRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::EigrpRegistry>() :] cb = {
        .AUTO_SUMMARIZATION = withCb<
            [](routing::eigrp::Eigrp& eigrp, bool& sum)
            {
                eigrp.enqueueSetAutoSummarization(sum);
            }
        >(),
        .AF_INTERFACE = withCb<
            [](routing::eigrp::Eigrp& eigrp, config::EigrpInterfaceRegistry* reg, const ::interface::InterfaceKey& key)
            {
                if (reg && !reg->isMasked())
                    reg->setMask(&reg->resolveParent<EigrpRegistry>()->get<&config::EigrpRegistry::AF_INTERFACE_DEFAULT>().get());
                eigrp.enqueueSetAfInterface(key, reg);
            }
        >(),
        .ROUTER_ID = withCb<
            [](routing::eigrp::Eigrp& eigrp, uint32_t* id)
            {
                eigrp.enqueueSetRouterId(id ? std::optional<uint32_t>(*id) : std::nullopt);
            }
        >(),
        .WEIGHTS = withCb<
            [](routing::eigrp::Eigrp& eigrp, EigrpWeight*)
            {
                eigrp.enqueueSyncTopology();
            }
        >(),
        .NEIGHBOR = withCb<
            [](routing::eigrp::Eigrp& eigrp, config::EigrpNeighborRegistry* reg, const types::IPAddress& ip)
            {
                if (reg)
                    reg->context().set(&eigrp.getNeighborContext(ip));
            }
        >(),
        .PASSIVE_INTERFACES = withCb<
            [](routing::eigrp::Eigrp& eigrp, ::interface::InterfaceKey& key, bool add)
            {
                eigrp.enqueueSetPassive(key, add);
            }
        >(),
        .SHUTDOWN = withCb<
            [](routing::eigrp::Eigrp& eigrp, bool& shut)
            {
                eigrp.enqueueSetShutdown(shut);
            }
        >(),
        .VARIANCE = withCb<
            [](routing::eigrp::Eigrp& eigrp, uint8_t&)
            {
                eigrp.enqueueSyncTopology();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::EigrpNeighborRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::EigrpNeighborRegistry>() :] cb = {
        .INTERFACE = withCb<
            [](routing::eigrp::EigrpNeighborContext& nbrCtx, ::interface::InterfaceKey* key)
            {
                nbrCtx.eigrp.enqueueSetUnicastNeighbor(nbrCtx.addr, key);
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::EigrpNamedRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::EigrpNamedRegistry>() :] cb = {
        .V4_INSTANCES = withCb<
            [](core::Global& global, config::EigrpRegistry* reg, const std::string& key)
            {
                core::VirtualRouter* vrf = global.getRoutingInstance(key);
                if (reg)
                {
                    vrf->addEigrpAutonomousSystem(
                        *reg, reg->resolveParent<EigrpNamedRegistry>()->get<&config::EigrpNamedRegistry::AS>().load(),
                        types::AddressFamily::IPv4);
                }
                else
                {
                    vrf->removeEigrpAutonomousSystem(
                        reg->resolveParent<EigrpNamedRegistry>()->get<&config::EigrpNamedRegistry::AS>().load(),
                        types::AddressFamily::IPv4);
                }
            }
        >(),
        .V6_INSTANCES = withCb<
            [](core::Global& global, config::EigrpRegistry* reg, const std::string& key)
            {
                core::VirtualRouter* vrf = global.getRoutingInstance(key);
                if (reg)
                {
                    vrf->addEigrpAutonomousSystem(
                        *reg, reg->resolveParent<EigrpNamedRegistry>()->get<&config::EigrpNamedRegistry::AS>().load(),
                        types::AddressFamily::IPv6);
                }
                else
                {
                    vrf->removeEigrpAutonomousSystem(
                        reg->resolveParent<EigrpNamedRegistry>()->get<&config::EigrpNamedRegistry::AS>().load(),
                        types::AddressFamily::IPv6);
                }
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::EigrpNamedRegistry>::validatorsBlob()
{
    static const typename [: config::validatorsOf<^^config::EigrpNamedRegistry>() :] vb = {
        .V4_INSTANCES = withVb<
            [](core::Global& global, std::string& key)
            {
                if (global.getRoutingInstance(key))
                    return true;
                // TODO add warning
                return false;
            }
        >(),
        .V6_INSTANCES = withVb<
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
