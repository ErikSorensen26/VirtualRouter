// RouteShow.cpp

#include "RouteShow.h"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "core/routing/RoutingTable.h"
#include "types/IPAddress.h"

namespace show::route
{
struct Kind
{
    const char* code;
    const char* subtype;
    const char* family; ///< The word a `show ip route <family>` names.
};

Kind kindOf(core::RouteSource source)
{
    switch (source)
    {
        case core::RouteSource::CONNECTED:      return {"C", "", "connected"};
        case core::RouteSource::STATIC:         return {"S", "", "static"};
        case core::RouteSource::EIGRP_INTERNAL: return {"D", "", "eigrp"};
        case core::RouteSource::EIGRP_EXTERNAL: return {"EX", "", "eigrp"};
        case core::RouteSource::OSPF_INTRA:     return {"O", "", "ospf"};
        case core::RouteSource::OSPF_INTER:     return {"O", "IA", "ospf"};
        case core::RouteSource::OSPF_EXTERNAL:  return {"O", "E2", "ospf"};
        case core::RouteSource::OSPF_NSSA:      return {"O", "N2", "ospf"};
        case core::RouteSource::BGP:            return {"B", "", "bgp"};
        case core::RouteSource::RIP:            return {"R", "", "rip"};
        case core::RouteSource::DYNAMIC:        return {"ND", "", "dynamic"};
        case core::RouteSource::UNKNOWN:        break;
    }
    return {"?", "", "unknown"};
}

std::string ipv4(uint32_t addr) { return types::IPv4Address(addr).toString(); }

// The classful network a prefix is grouped under: Cisco heads each group with it.
std::pair<uint32_t, uint8_t> major(uint32_t prefix)
{
    const uint8_t first = static_cast<uint8_t>(prefix >> 24);
    const uint8_t length = first < 128 ? 8 : first < 192 ? 16 : 24;
    const uint32_t mask = length == 0 ? 0 : (0xFFFFFFFFu << (32 - length));
    return {prefix & mask, length};
}

Stat::Stat(core::Global& global, const std::optional<std::string>& only, const std::optional<uint32_t>& address) : StatRoot(global)
{
    core::VirtualRouter* vrf = global.getRoutingInstance();
    if (!vrf) return;

    std::vector<core::RibEntry<uint32_t>> table;
    for (const auto& entry : vrf->getRib().snapshot4())
    {
        if (entry.empty()) continue;
        if (only && *only != kindOf(entry.source).family) continue;
        table.push_back(entry);
    }

    if (address)
    {
        // Only the route the address would take: of the prefixes that hold it, the longest.
        const core::RibEntry<uint32_t>* best = nullptr;
        for (const auto& entry : table)
        {
            const uint32_t mask = entry.length == 0 ? 0 : (0xFFFFFFFFu << (32 - entry.length));
            if ((*address & mask) != entry.prefix) continue;
            if (!best || entry.length > best->length) best = &entry;
        }
        std::vector<core::RibEntry<uint32_t>> kept;
        if (best) kept.push_back(*best);
        table = std::move(kept);
    }

    std::map<std::pair<uint32_t, uint8_t>, std::vector<core::RibEntry<uint32_t>>> groups;
    for (const auto& entry : table)
        groups[major(entry.prefix)].push_back(entry);

    for (auto& [parent, entries] : groups)
    {
        std::ranges::sort(entries, [](const auto& a, const auto& b) { return std::tie(a.prefix, a.length) < std::tie(b.prefix, b.length); });

        NetworkStat net;
        std::set<uint8_t> lengths;
        for (const auto& e : entries) lengths.insert(e.length);
        net.subnets = static_cast<uint32_t>(entries.size());
        net.masks = static_cast<uint32_t>(lengths.size());
        net.variably_subnetted = lengths.size() > 1 ? "true" : "false";
        // The default route is listed bare, without a "subnetted" heading of its own.
        const bool bare = parent.first == 0 && lengths.size() == 1 && *lengths.begin() == 0;
        net.network = bare ? std::string{} : lengths.size() > 1 ? ipv4(parent.first) + "/" + std::to_string(parent.second)
                                         : ipv4(entries.front().prefix) + "/" + std::to_string(entries.front().length);

        for (const auto& e : entries)
        {
            const Kind kind = kindOf(e.source);
            RouteStat row;
            row.code = kind.code;
            row.subtype = kind.subtype;
            row.prefix = ipv4(e.prefix) + "/" + std::to_string(e.length);
            row.distance = std::to_string(e.adminDistance);
            row.metric = std::to_string(e.metric);

            const auto& first = e.nextHops[0];
            row.connected = first.nextHop ? "false" : "true";
            if (first.nextHop) row.next_hop = ipv4(*first.nextHop);
            row.interface = first.iface.toString();

            for (uint8_t i = 1; i < e.nextHopCount; ++i)
            {
                if (!row.extra_hops.empty()) row.extra_hops += '\n';
                row.extra_hops += "[" + row.distance + "/" + row.metric + "] via ";
                row.extra_hops += e.nextHops[i].nextHop ? ipv4(*e.nextHops[i].nextHop) : std::string("directly connected");
                row.extra_hops += ", " + e.nextHops[i].iface.toString();
            }

            if (e.prefix == 0 && e.length == 0)
            {
                row.best = "true";
                if (gateway_.empty() && first.nextHop) gateway_ = ipv4(*first.nextHop);
            }
            net.routes.push_back(std::move(row));
        }
        networks_.push_back(std::move(net));
    }
}
}

namespace show::route6
{
namespace
{
const char* codeOf(core::RouteSource source)
{
    switch (source)
    {
        case core::RouteSource::CONNECTED:      return "C";
        case core::RouteSource::STATIC:         return "S";
        case core::RouteSource::EIGRP_INTERNAL: return "D";
        case core::RouteSource::EIGRP_EXTERNAL: return "EX";
        case core::RouteSource::OSPF_INTRA:     return "O";
        case core::RouteSource::OSPF_INTER:     return "OI";
        case core::RouteSource::OSPF_EXTERNAL:  return "OE2";
        case core::RouteSource::OSPF_NSSA:      return "ON2";
        case core::RouteSource::BGP:            return "B";
        case core::RouteSource::RIP:            return "R";
        case core::RouteSource::DYNAMIC:        return "ND";
        case core::RouteSource::UNKNOWN:        break;
    }
    return "?";
}
}

Stat::Stat(core::Global& global) : StatRoot(global)
{
    core::VirtualRouter* vrf = global.getRoutingInstance();
    if (!vrf) return;

    auto table = vrf->getRib().snapshot6();
    std::ranges::sort(table, [](const auto& a, const auto& b) {
        return std::tie(a.prefix, a.length) < std::tie(b.prefix, b.length);
    });

    for (const auto& e : table)
    {
        if (e.empty()) continue;
        RouteStat row;
        row.code = codeOf(e.source);
        row.prefix = types::IPv6Address(e.prefix).toString() + "/" + std::to_string(e.length);
        row.distance = std::to_string(e.adminDistance);
        row.metric = std::to_string(e.metric);
        const auto& hop = e.nextHops[0];
        if (hop.nextHop) row.next_hop = types::IPv6Address(*hop.nextHop).toString();
        row.interface = hop.iface.toString();
        routes_.push_back(std::move(row));
    }
}
}

namespace show::routesummary
{
std::string Stat::maximum_paths() const { return std::to_string(MAX_NEXTHOP); }

Stat::Stat(core::Global& global) : StatRoot(global)
{
    core::VirtualRouter* vrf = global.getRoutingInstance();
    if (!vrf) return;

    struct Count
    {
        uint32_t subnets = 0;
        uint64_t memory = 0;
        std::set<std::pair<uint32_t, uint8_t>> networks;
    };
    // Keyed by the source and the process that installed the routes, connected and static first.
    std::map<std::tuple<int, std::string, uint64_t>, Count> counts;
    for (const auto& e : vrf->getRib().snapshot4())
    {
        if (e.empty()) continue;
        const std::string family = route::kindOf(e.source).family;
        const int rank = e.source == core::RouteSource::CONNECTED ? 0 : e.source == core::RouteSource::STATIC ? 1 : 2;
        const bool hasProcess = rank == 2 && e.processId != 0;
        Count& c = counts[{rank, family, hasProcess ? e.processId : 0}];
        ++c.subnets;
        c.memory += sizeof(e);
        c.networks.insert(route::major(e.prefix));
    }

    for (const auto& [key, c] : counts)
    {
        SourceStat row;
        row.route_source = std::get<1>(key);
        if (std::get<2>(key) != 0) row.route_source += " " + std::to_string(std::get<2>(key));
        row.networks = static_cast<uint32_t>(c.networks.size());
        row.subnets = c.subnets;
        row.memory = c.memory;
        networks_ += row.networks;
        subnets_ += row.subnets;
        memory_ += row.memory;
        sources_.push_back(std::move(row));
    }
}
}
