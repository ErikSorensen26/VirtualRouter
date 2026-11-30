// InterfaceRegistry.cpp

#include "registry/config/interface/InterfaceRegistry.h"

#undef IP_MTU
#undef IPV6_MTU
#undef IPV6_NEXTHOP

#include "core/VirtualRouter.h"
#include "core/Global.h"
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
                const bool add = (reg != nullptr);

                for (auto af : {types::AddressFamily::IPv4, types::AddressFamily::IPv6})
                {
                    routing::ospf::OspfProcess* proc = vrf->getOspfv3(procId, af);
                    if (!proc)
                        continue;

                    // This callback runs on the configuration thread, but
                    // areas, the interface list, and the LSDB may only be
                    // touched on the OSPF process scheduler. Creating an
                    // OspfInterface here raced with SPF/origination and could
                    // leave a valueless LsaBody variant behind (corrupting a
                    // Router-LSA). Post the whole update instead.
                    proc->post([proc, &iface, af, add] {
                        if (add && iface.getVRF()->getGlobal().isConfigLoading())
                            return; // finishConfigLoad -> syncOspfV3Interfaces

                        if (!add)
                        {
                            // The AF config is gone; remove every area this
                            // hardware interface was attached to.
                            proc->getIfaceMgr().removeInterfacesFor(iface.configs.key.getId());
                            return;
                        }

                        auto regs = iface.configs.getConfigs().get<&config::InterfaceRegistry::OSPFV3>();
                        auto regIt = regs.find(proc->procId);
                        if (regIt == regs.end())
                            return;

                        auto* afReg = regIt->second;
                        const config::OspfGlobalInterfaceRegistry& afCfg =
                            af == types::AddressFamily::IPv4 ? afReg->get<&config::OspfInterfaceAfRegistry::IPV4>().get()
                                                              : afReg->get<&config::OspfInterfaceAfRegistry::IPV6>().get();
                        // The configured `ospfv3 <proc> <af> area <id>` decides the
                        // area; passing 0 put every OSPFv3 interface in the
                        // backbone, so area-scoped LSAs leaked across areas.
                        auto areaCfg = afCfg.get<&config::OspfGlobalInterfaceRegistry::AREA_ID>();
                        uint32_t areaId = areaCfg.hasValue() ? areaCfg.load() : 0;
                        routing::ospf::OspfInterfaceId id{iface.configs.key.getId(), areaId};
                        proc->getIfaceMgr().createInterface(iface, id, afCfg);
                    });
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
