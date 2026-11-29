// InterfaceRegistry.cpp

#include "registry/config/interface/InterfaceRegistry.h"

#undef IP_MTU
#undef IPV6_MTU
#undef IPV6_NEXTHOP

#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "routing/ospf/OspfProcess.h"
#include "routing/ospf/interface/InterfaceId.hpp"

namespace config
{
consteval { config::defineHooks<config::InterfaceRegistry>(); }

template <>
const void* Registry<config::InterfaceRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::InterfaceRegistry>() :] cb = {
        .IP_ADDRESS = withCb<
            [](::interface::Interface& iface, types::IPv4Prefix* ip)
            {
                if (ip)
                    iface.setIPv4(*ip);
                else
                    iface.removeIPv4(nullptr);
            }
        >(),
        .IP_ADDRESS_SECONDARY = withCb<
            [](::interface::Interface& iface, InterfaceSecondaryAddress& ip, bool add)
            {
                if (add)
                    iface.setIPv4(ip.prefix, true);
                else
                    iface.removeIPv4(&ip.prefix);
            }
        >(),
        .IP_ADDRESS_DHCP = withCb<
            [](::interface::Interface& iface, bool&)
            {
                iface.configs.syncPrimaryIP(); // TODO
            }
        >(),
        .OSPFV3 = withCb<
            [](::interface::Interface& iface, OspfInterfaceAfRegistry* reg, const uint16_t& procId)
            {
                routing::ospf::OspfInterfaceId id{iface.configs.key.getId(), 0};
                core::VirtualRouter* vrf = iface.getVRF();

                for (auto af : {types::AddressFamily::IPv4, types::AddressFamily::IPv6})
                {
                    routing::ospf::OspfProcess* proc = vrf->getOspfv3(procId, af);
                    if (!proc)
                        continue;

                    if (reg)
                    {
                        const config::OspfGlobalInterfaceRegistry& afCfg =
                            af == types::AddressFamily::IPv4 ? reg->get<&config::OspfInterfaceAfRegistry::IPV4>().get()
                                                              : reg->get<&config::OspfInterfaceAfRegistry::IPV6>().get();
                        proc->getIfaceMgr().createInterface(iface, id, afCfg);
                    }
                    else
                    {
                        proc->getIfaceMgr().removeInterface(id);
                    }
                }
            }
        >(),
        .SHUTDOWN = withCb<
            [](::interface::Interface& iface, bool& shut)
            {
                iface.shutdown(shut);
            }
        >()
    };
    return &cb;
}

}
