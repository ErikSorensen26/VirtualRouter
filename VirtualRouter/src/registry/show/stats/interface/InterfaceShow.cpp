// InterfaceShow.cpp

#include "registry/show/stats/interface/InterfaceShow.h"
#include "registry/show/data/Binding.hpp"

#include <algorithm>

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"

namespace show::interfaces
{
namespace
{
bool adminUpOf(const interface::Interface& iface) { return !iface.shutdownFlag.load(std::memory_order_relaxed); }
bool lineUpOf(const interface::Interface& iface) { return adminUpOf(iface) && iface.carrierFlag.load(std::memory_order_relaxed); }

// A rate as the n/255 load IOS prints: at least 1, and 1 when the bandwidth is unknown.
uint32_t loadOf(uint64_t bps, uint32_t bandwidthKbps)
{
    return bandwidthKbps ? static_cast<uint32_t>(std::clamp<uint64_t>(bps / 1000 * 255 / bandwidthKbps, 1, 255)) : 1;
}
}

interface::InterfaceKey Interface::if_name() const { return owner.configs.key; }

std::string Interface::if_vrf() const
{
    core::VirtualRouter* vrf = owner.getVRF();
    return vrf ? ::show::vrfLabel(vrf->getName()) : std::string{};
}

types::IPAddress Interface::if_ip_address() const
{
    return owner.configs.ipv4.hasPrimaryAddress() ? types::IPAddress(owner.configs.ipv4.getPrimaryAddress()) : types::IPAddress{};
}

types::IPPrefix Interface::if_ipv4_address() const
{
    return owner.configs.ipv4.hasPrimaryAddress() ? types::IPPrefix(owner.configs.ipv4.getPrimaryPrefix(true)) : types::IPPrefix{};
}

bool Interface::if_ip_enabled() const { return owner.configs.ipv4.hasPrimaryAddress(); }

types::IPAddress Interface::if_broadcast_address() const
{
    return owner.configs.ipv4.hasPrimaryAddress() ? types::IPAddress(uint32_t{0xFFFFFFFF}) : types::IPAddress{};
}

bool Interface::if_proxy_arp() const
{
    core::VirtualRouter* vrf = owner.getVRF();
    return vrf && vrf->getGlobal().getConfigs().get<&config::GlobalRegistry::IP_ARP_PROXY>().load();
}

std::string Interface::if_icmp_redirects() const
{
    core::VirtualRouter* vrf = owner.getVRF();
    if (!vrf) return "never sent";
    auto& globals = vrf->getGlobal().getConfigs();
    const bool sent = globals.get<&config::GlobalRegistry::IP_ICMP_REDIRECT_HOST>().load() ||
                      globals.get<&config::GlobalRegistry::IP_ICMP_REDIRECT_SUBNET>().load();
    return sent ? "always sent" : "never sent";
}

LinkState Interface::if_admin_state() const { return adminUpOf(owner) ? LinkState::UP : LinkState::DOWN; }
LinkState Interface::if_line_state() const { return lineUpOf(owner) ? LinkState::UP : LinkState::DOWN; }
bool Interface::if_admin_up() const { return adminUpOf(owner); }
bool Interface::if_line_up() const { return lineUpOf(owner); }
LinkState Interface::if_status() const
{
    if (!adminUpOf(owner)) return LinkState::ADMINISTRATIVELY_DOWN;
    return lineUpOf(owner) ? LinkState::UP : LinkState::DOWN;
}

LinkState Interface::if_protocol() const { return if_line_state(); }

std::string Interface::if_addresses() const
{
    std::string out;
    const auto add = [&](const types::IPv6Address& a) {
        if (!out.empty()) out += ", ";
        out += a.toString();
    };
    if (const types::IPv6Address local = owner.configs.ipv6.getLocalAddress(); local.addr) add(local);
    for (const types::IPv6Address& a : owner.configs.ipv6.getRoutableList()) add(a);
    return out;
}

types::Mac Interface::if_burned_in_address() const { return owner.configs.hwInfo.mac; }

uint32_t Interface::if_bandwidth() const { return owner.configs.getBandwidth(); }

uint32_t Interface::if_keepalive() const
{
    return registry().get<&config::InterfaceRegistry::KEEPALIVE>().load()
               ? registry().get<&config::InterfaceRegistry::KEEPALIVE_PERIOD>().load()
               : 0;
}

uint32_t Interface::if_arp_timeout() const
{
    return registry().get<&config::InterfaceRegistry::ARP>().get().get<&config::ArpRegistry::TIMEOUT>().load();
}

uint16_t Interface::if_vlan_id() const { return 0; }

uint64_t Interface::if_packets_input() const { return owner.rxFrames.load(std::memory_order_relaxed); }

uint32_t Interface::if_txload() const { return loadOf(if_output_bps.load(std::memory_order_relaxed), if_bandwidth()); }

uint32_t Interface::if_rxload() const { return loadOf(if_input_bps.load(std::memory_order_relaxed), if_bandwidth()); }

uint32_t Interface::if_reliability() const
{
    const uint64_t packets = if_packets_input() + if_packets_output.load(std::memory_order_relaxed);
    const uint64_t errors = if_input_errors.load(std::memory_order_relaxed) + if_output_errors.load(std::memory_order_relaxed);
    return packets ? static_cast<uint32_t>(255 - std::min<uint64_t>(errors * 255 / packets, 255)) : 255;
}
}

show::ShowContext show::interfaces::Interface::showContext() { return show::contextOf(*this); }
