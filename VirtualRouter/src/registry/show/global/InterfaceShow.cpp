// InterfaceShow.cpp

#include "InterfaceShow.h"

#include <algorithm>
#include <tuple>

#include "core/Global.h"
#include "registry/show/Dotted.hpp"
#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "interface/InterfaceManager.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"

namespace show::interfaces
{
namespace
{
const char* yesNo(bool v) { return v ? "true" : "false"; }
}

Stat::Stat(core::Global& global, const interface::InterfaceKey& only) : StatRoot(global)
{
    global.forEachRoutingInstance([&](core::VirtualRouter& vrf) {
        for (const auto& [key, iface] : vrf.getInterfaceManager().snapshot())
        {
            if (!iface) continue;
            if (only.getId() != 0 && iface->configs.key != only) continue;
            InterfaceStat row;
            row.name = iface->configs.key.toString();
            row.interface = row.name;
            row.vrf = ::show::vrfLabel(vrf.getName());

            if (iface->configs.ipv4.hasPrimaryAddress())
            {
                row.ip_address = iface->configs.ipv4.getPrimaryAddress().toString();
                row.ipv4_address = iface->configs.ipv4.getPrimaryPrefix(true).toString();
                row.ip_enabled = "true";
                row.broadcast_address = "255.255.255.255";
            }

            auto& globals = global.getConfigs();
            row.proxy_arp = globals.get<&config::GlobalRegistry::IP_ARP_PROXY>().load() ? "true" : "false";
            row.icmp_redirects = globals.get<&config::GlobalRegistry::IP_ICMP_REDIRECT_HOST>().load() ||
                                 globals.get<&config::GlobalRegistry::IP_ICMP_REDIRECT_SUBNET>().load() ? "always sent" : "never sent";

            const bool adminUp = !iface->shutdownFlag.load(std::memory_order_relaxed);
            const bool lineUp = adminUp && iface->carrierFlag.load(std::memory_order_relaxed);
            row.status = !adminUp ? "administratively down" : lineUp ? "up" : "down";
            row.protocol = lineUp ? "up" : "down";
            row.admin_up = yesNo(adminUp);
            row.line_up = yesNo(lineUp);

            row.mac_address = iface->configs.getMac().toString();
            row.burned_in_address = iface->configs.hwInfo.mac.toString();
            if (auto description = iface->configs.getConfigs().get<&config::InterfaceRegistry::DESCRIPTION>(); description.hasValue())
                row.description = description.load();
            row.mtu = iface->configs.getConfigs().get<&config::InterfaceRegistry::MTU>().load();
            row.bandwidth = iface->configs.getBandwidth();
            row.packets_input = iface->rxFrames.load(std::memory_order_relaxed);

            rows_.push_back(std::move(row));
        }
    });
    std::ranges::sort(rows_, [](const InterfaceStat& a, const InterfaceStat& b) { return std::tie(a.vrf, a.name) < std::tie(b.vrf, b.name); });
}
}
