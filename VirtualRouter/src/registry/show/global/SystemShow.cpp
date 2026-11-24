// SystemShow.cpp

#include "SystemShow.h"

#include <algorithm>
#include <ctime>
#include <tuple>
#include <mutex>

#include "core/Global.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/policy/PrefixListRegistry.h"
#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "interface/InterfaceManager.h"
#include "registry/show/Dotted.hpp"
#include "types/IPAddress.h"
#include "services/dhcp/dhcpv4/DhcpServer.h"
#include "services/dhcp/dhcpv4/IPv4LeaseManager.h"

namespace show::clock
{
Stat::Stat(core::Global& global) : StatRoot(global)
{
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
    gmtime_r(&now, &parts);

    static const char* const weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    // The format's duration reads seconds, so the time is the seconds into the day.
    time_ = std::to_string(parts.tm_hour * 3600 + parts.tm_min * 60 + parts.tm_sec);
    weekday_ = weekdays[parts.tm_wday];
    month_ = months[parts.tm_mon];
    day_ = std::to_string(parts.tm_mday);
    year_ = std::to_string(parts.tm_year + 1900);
}
}

namespace show::ipv6
{
Stat::Stat(core::Global& global) : StatRoot(global)
{
    global.forEachRoutingInstance([&](core::VirtualRouter& vrf) {
        for (const auto& [key, iface] : vrf.getInterfaceManager().snapshot())
        {
            if (!iface) continue;
            InterfaceStat row;
            row.interface = iface->configs.key.toString();

            const bool adminUp = !iface->shutdownFlag.load(std::memory_order_relaxed);
            const bool lineUp = adminUp && iface->carrierFlag.load(std::memory_order_relaxed);
            row.admin_state = adminUp ? "up" : "administratively down";
            row.line_state = lineUp ? "up" : "down";
            row.admin_up = adminUp ? "true" : "false";
            row.line_up = lineUp ? "true" : "false";

            // The link-local address first, then the routable ones.
            std::vector<types::IPv6Address> addresses;
            if (const types::IPv6Address local = iface->configs.ipv6.getLocalAddress(); local.addr) addresses.push_back(local);
            for (const types::IPv6Address& a : iface->configs.ipv6.getRoutableList()) addresses.push_back(a);
            for (const types::IPv6Address& a : addresses)
            {
                if (!row.addresses.empty()) row.addresses += ", ";
                row.addresses += a.toString();
            }
            rows_.push_back(std::move(row));
        }
    });
    std::ranges::sort(rows_, {}, &InterfaceStat::interface);
}
}

namespace show::vrf
{
Stat::Stat(core::Global& global) : StatRoot(global)
{
    global.forEachRoutingInstance([&](core::VirtualRouter& vrf) {
        VrfStat row;
        row.name = ::show::vrfLabel(vrf.getName());

        for (types::AddressFamily af : vrf.enabledAddressFamilies)
        {
            if (af == types::AddressFamily::IPv4) row.protocols += row.protocols.empty() ? "ipv4" : ",ipv4";
            else if (af == types::AddressFamily::IPv6) row.protocols += row.protocols.empty() ? "ipv6" : ",ipv6";
        }

        std::vector<std::string> names;
        for (const auto& [key, iface] : vrf.getInterfaceManager().snapshot())
            if (iface) names.push_back(iface->configs.key.toString());
        std::ranges::sort(names);
        for (size_t i = 0; i < names.size(); ++i)
        {
            if (i == 0) row.interface = names[i];
            else row.extra_interfaces += (row.extra_interfaces.empty() ? "" : "\n") + names[i];
        }
        rows_.push_back(std::move(row));
    });
    // The default VRF leads, the rest by name.
    std::ranges::sort(rows_, [](const VrfStat& a, const VrfStat& b) {
        return std::pair(a.name != "default", a.name) < std::pair(b.name != "default", b.name);
    });
}
}

namespace show::dhcp
{
Stat::Stat(core::Global& global, services::dhcp::DhcpServer* server) : StatRoot(global)
{
    // No server exists until one is configured; then there are no bindings to list.
    if (!server) return;

    std::vector<const services::dhcp::IPv4LeaseManager*> scopes;
    {
        std::lock_guard<std::mutex> lock(server->serverMutex);
        for (const auto& [name, network] : server->networks)
            if (network && network->leaseManager) scopes.push_back(network->leaseManager);
    }
    read(scopes);
}

Stat::Stat(core::Global& global, const std::vector<const services::dhcp::IPv4LeaseManager*>& scopes) : StatRoot(global)
{
    read(scopes);
}

void Stat::read(const std::vector<const services::dhcp::IPv4LeaseManager*>& scopes)
{
    const std::time_t now = std::time(nullptr);
    for (const services::dhcp::IPv4LeaseManager* scope : scopes)
    {
        for (const auto& lease : scope->snapshot())
        {
            BindingStat row;
            row.address = types::IPv4Address(lease.ip).toString();
            row.client_id = lease.clientId;

            const std::time_t ends = now + lease.secondsLeft;
            std::tm parts{};
            gmtime_r(&ends, &parts);
            char buf[32];
            std::strftime(buf, sizeof(buf), "%b %d %Y %I:%M %p", &parts);
            row.lease_expiration = buf;
            rows_.push_back(std::move(row));
        }
    }
    std::ranges::sort(rows_, {}, &BindingStat::address);
}
}

namespace show::prefixlist
{
Stat::Stat(core::Global& global, const std::string& only) : StatRoot(global)
{
    using List = config::PrefixListRegistry<types::IPv4Prefix>;

    for (const auto& [name, list] : global.getConfigs().get<&config::GlobalRegistry::IP_PREFIX_LIST>().get())
    {
        if (!list || (!only.empty() && name != only)) continue;

        struct Raw { uint32_t sequence; std::string action; std::string prefix; uint8_t ge; uint8_t le; };
        std::vector<Raw> raw;
        const auto collect = [&](const char* action, const auto& field) {
            field.readEach([&](const auto& entry) {
                raw.push_back({std::get<0>(entry), action, std::get<1>(entry).value.toString(), std::get<2>(entry).value, std::get<3>(entry).value});
            });
        };
        collect("permit", list->template get<&List::PERMIT>());
        collect("deny", list->template get<&List::DENY>());
        std::ranges::sort(raw, {}, &Raw::sequence);

        ListStat row;
        row.name = name;
        row.entry_count = static_cast<uint32_t>(raw.size());
        for (const Raw& r : raw)
        {
            EntryStat e;
            e.sequence = std::to_string(r.sequence);
            e.action = r.action;
            e.prefix = r.prefix;
            if (r.ge) e.ge = std::to_string(r.ge);
            if (r.le) e.le = std::to_string(r.le);
            row.entries.push_back(std::move(e));
        }
        rows_.push_back(std::move(row));
    }
    std::ranges::sort(rows_, {}, &ListStat::name);
}
}

namespace show::history
{
Stat::Stat(core::Global& global, const std::vector<std::string>& commands) : StatRoot(global)
{
    for (const std::string& command : commands)
        rows_.emplace_back(command);
}
}
