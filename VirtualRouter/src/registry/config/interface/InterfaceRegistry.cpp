// InterfaceRegistry.cpp

#include "registry/config/interface/InterfaceRegistry.h"

#undef IP_MTU
#undef IPV6_MTU
#undef IPV6_NEXTHOP

#include "core/VirtualRouter.h"
#include "core/Global.h"
#include "interface/Interface.h"
#include "routing/ospf/OspfProcess.h"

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
        .IPV6_ADDRESS_PRIMARY = withCb<
            [](::interface::Interface& iface, types::IPv6Prefix* ip)
            {
                if (ip)
                    iface.setIPv6(*ip);
                else
                    iface.removeIPv6(nullptr);
            }
        >(),
        .IPV6_ADDRESS = withCb<
            [](::interface::Interface& iface, InterfaceIPv6Address& addr, bool add)
            {
                if (add)
                    iface.setIPv6(addr.address, addr.eui64);
                else
                    iface.removeIPv6(&addr.address);
            }
        >(),
        .OSPFV3 = withCb<
            [](::interface::Interface& iface, OspfInterfaceAfRegistry* reg, const uint16_t& procId)
            {
                core::VirtualRouter* vrf = iface.getVRF();

                for (auto af : {types::AddressFamily::IPv4, types::AddressFamily::IPv6})
                {
                    routing::ospf::OspfProcess* proc = vrf->getOspfv3(procId, af);
                    if (!proc)
                        continue;

                    if (!reg)
                    {
                        // The AF config is gone; remove every area this hardware interface was attached to.
                        proc->getIfaceMgr().removeInterfacesFor(iface.configs.key.getId());
                        continue;
                    }

                    // While a config file loads, the area may not be read yet; syncOspfV3Interfaces attaches it afterwards.
                    if (!vrf->getGlobal().isConfigLoading())
                        proc->getIfaceMgr().attachOspfv3(iface, *reg);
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
