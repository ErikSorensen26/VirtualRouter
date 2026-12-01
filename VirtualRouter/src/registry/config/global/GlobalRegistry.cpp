// GlobalRegistry.cpp

#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/router/EigrpRegistry.h"
#include "registry/config/router/OspfRegistry.h"

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "routing/ospf/OspfProcess.h"

namespace config
{
consteval { config::defineHooks<config::GlobalRegistry>(); }

template <>
const void* Registry<config::GlobalRegistry>::validatorsBlob()
{
    static const typename [: config::validatorsOf<^^config::GlobalRegistry>() :] vb = {
        .ROUTER_BGP = withVb<[](core::Global& global, uint32_t&) {
            return global.getBgp() == nullptr;
            // TODO add debug message
        }>()
    };
    return &vb;
}

template <>
const void* Registry<config::GlobalRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::GlobalRegistry>() :] cb = {
        .INTERFACE = withCb<
            [](core::Global& g, config::InterfaceRegistry* reg, const ::interface::InterfaceKey& key)
            {
                if (reg) 
                    g.addInterface(key, *reg);
                else
                    g.removeInterface(key);
            }
        >(),
        .ROUTER_BGP = withCb<
            [](core::Global& g, config::BgpRegistry* reg, const uint32_t& key)
            {
                if (reg)
                    g.addBgp(*reg, key);
                else
                    g.removeBgp(key);
            }
        >(),
        .ROUTER_EIGRP = withCb<
            [](core::Global& g, config::EigrpNamedRegistry* reg, const uint16_t& key)
            {
                if (reg)
                {
                    reg->context().set(&g);
                    reg->get<&config::EigrpNamedRegistry::AS>().set(key);
                }
                else
                {
                    g.removeEigrp(key);
                }
            }
        >(),
        .ROUTER_OSPFV3 = withCb<
            [](core::Global& g, config::OspfRegistry* reg, const uint16_t& key)
            {
                if (reg)
                {
                    reg->context().set(&g.getRoutingInstance(DEFAULT_VRF)->getOspfv3Instance(key));
                    reg->get<&config::OspfRegistry::PROCESS_ID>().set(key);
                }
            }
        >(),
        .VRF_CONFIGS = withCb<
            [](core::Global& g, config::VrfRegistry* reg, const std::string& key)
            {
                if (reg)
                    g.addRoutingInstance(key, *reg);
                else
                    g.removeRoutingInstance(key);
            }
        >(),
        .IPV6_UNICAST_ROUTING = withCb<[](core::Global& g, bool& v) { g.setIPv6UnicastRouting(v); }>()
    };
    return &cb;
}
}
