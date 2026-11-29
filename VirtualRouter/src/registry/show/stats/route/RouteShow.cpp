// RouteShow.cpp

#include "registry/show/stats/route/RouteShow.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <tuple>

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "core/routing/RoutingTable.h"
#include "core/routing/rib/Rib.hpp"
#include "types/IPAddress.h"

namespace show::route
{
struct Kind
{
    std::optional<Code> code;
    std::optional<Subtype> subtype;    // Unset for a route with no OSPF kind.
    std::optional<Source> source;      // The protocol that installed the route, with every OSPF and EIGRP kind as its protocol.
    const char* family;                // The word a `show ip route <family>` names.
    std::optional<route6::Code> code6; // The code `show ipv6 route` prints.
};

Kind kindOf(core::RouteSource source)
{
    switch (source)
    {
        case core::RouteSource::CONNECTED:      return {Code::C, std::nullopt, Source::CONNECTED, "connected", route6::Code::C};
        case core::RouteSource::STATIC:         return {Code::S, std::nullopt, Source::STATIC, "static", route6::Code::S};
        case core::RouteSource::EIGRP_INTERNAL: return {Code::D, std::nullopt, Source::EIGRP, "eigrp", route6::Code::D};
        case core::RouteSource::EIGRP_EXTERNAL: return {Code::EX, std::nullopt, Source::EIGRP, "eigrp", route6::Code::EX};
        case core::RouteSource::OSPF_INTRA:     return {Code::O, std::nullopt, Source::OSPF, "ospf", route6::Code::O};
        case core::RouteSource::OSPF_INTER:     return {Code::O, Subtype::IA, Source::OSPF, "ospf", route6::Code::OI};
        case core::RouteSource::OSPF_EXTERNAL:  return {Code::O, Subtype::E2, Source::OSPF, "ospf", route6::Code::OE2};
        case core::RouteSource::OSPF_NSSA:      return {Code::O, Subtype::N2, Source::OSPF, "ospf", route6::Code::ON2};
        case core::RouteSource::BGP:            return {Code::B, std::nullopt, Source::BGP, "bgp", route6::Code::B};
        case core::RouteSource::RIP:            return {Code::R, std::nullopt, Source::RIP, "rip", route6::Code::R};
        case core::RouteSource::DYNAMIC:        return {Code::ND, std::nullopt, Source::DYNAMIC, "dynamic", route6::Code::ND};
        case core::RouteSource::UNKNOWN:        break;
    }
    return {std::nullopt, std::nullopt, std::nullopt, "unknown", std::nullopt};
}

// The classful network a prefix is grouped under: Cisco heads each group with it.
std::pair<uint32_t, uint8_t> major(uint32_t prefix)
{
    const uint8_t first = static_cast<uint8_t>(prefix >> 24);
    const uint8_t length = first < 128 ? 8 : first < 192 ? 16 : 24;
    const uint32_t mask = length == 0 ? 0 : (0xFFFFFFFFu << (32 - length));
    return {prefix & mask, length};
}

std::optional<Code> RouteStat::route_code() const { return kindOf(entry->source).code; }
std::optional<Subtype> RouteStat::route_subtype() const { return kindOf(entry->source).subtype; }
std::optional<Source> RouteStat::route_source() const { return kindOf(entry->source).source; }
bool RouteStat::route_best() const { return entry->prefix == 0 && entry->length == 0; }
types::IPPrefix RouteStat::route_prefix() const { return types::IPPrefix(entry->prefix, entry->length); }
bool RouteStat::route_connected() const { return !entry->nextHops[0].nextHop; }
uint32_t RouteStat::route_distance() const { return entry->adminDistance; }
uint64_t RouteStat::route_metric() const { return entry->metric; }

std::optional<types::IPAddress> RouteStat::route_next_hop() const
{
    if (!entry->nextHops[0].nextHop) return std::nullopt;
    return types::IPAddress(*entry->nextHops[0].nextHop);
}

interface::InterfaceKey RouteStat::route_interface() const { return entry->nextHops[0].iface; }

std::string RouteStat::route_extra_hops() const
{
    std::string out;
    for (uint8_t i = 1; i < entry->nextHopCount; ++i)
    {
        if (!out.empty()) out += '\n';
        out += "[" + std::to_string(route_distance()) + "/" + std::to_string(route_metric()) + "] via ";
        out += entry->nextHops[i].nextHop ? types::IPv4Address(*entry->nextHops[i].nextHop).toString() : std::string("directly connected");
        out += ", " + entry->nextHops[i].iface.toString();
    }
    return out;
}

std::optional<types::IPAddress> gatewayOf(core::VirtualRouter& vrf)
{
    for (const core::RibEntry<uint32_t>* e : vrf.getRib().bestRoutes4())
    {
        if (e->empty() || e->prefix != 0 || e->length != 0) continue;
        if (!e->nextHops[0].nextHop) return std::nullopt;
        return types::IPAddress(*e->nextHops[0].nextHop);
    }
    return std::nullopt;
}

std::vector<NetworkStat> networksOf(core::VirtualRouter& vrf, const types::IPv4Address* address)
{
    std::vector<NetworkStat> out;

    // Read under the table's guard; the rows borrow entries the show's guard keeps alive.
    const auto table = vrf.getRib().bestRoutes4();
    // With an address, the one route a packet to it would take: the longest prefix that holds it.
    const core::RibEntry<uint32_t>* match = nullptr;
    if (address)
    {
        const uint32_t wanted = *address;
        for (const core::RibEntry<uint32_t>* entry : table)
        {
            if (entry->empty()) continue;
            const uint32_t mask = entry->length == 0 ? 0 : 0xFFFFFFFFu << (32 - entry->length);
            if ((wanted & mask) == (entry->prefix & mask) && (!match || entry->length > match->length)) match = entry;
        }
    }

    std::map<std::pair<uint32_t, uint8_t>, std::vector<const core::RibEntry<uint32_t>*>> groups;
    for (const core::RibEntry<uint32_t>* entry : table)
        if (!entry->empty() && (!address || entry == match)) groups[major(entry->prefix)].push_back(entry);

    out.reserve(groups.size());
    for (auto& [parent, entries] : groups)
    {
        std::ranges::sort(entries, [](const auto* a, const auto* b) { return std::tie(a->prefix, a->length) < std::tie(b->prefix, b->length); });

        std::set<uint8_t> lengths;
        for (const auto* e : entries) lengths.insert(e->length);
        // The default route is listed bare, without a "subnetted" heading of its own.
        const bool bare = parent.first == 0 && lengths.size() == 1 && *lengths.begin() == 0;
        std::optional<types::IPPrefix> network;
        if (!bare)
            network = lengths.size() > 1 ? types::IPPrefix(parent.first, parent.second)
                                         : types::IPPrefix(entries.front()->prefix, entries.front()->length);
        std::vector<RouteStat> routes;
        routes.reserve(entries.size());
        for (const auto* e : entries) routes.emplace_back(e);
        out.emplace_back(network, static_cast<uint32_t>(lengths.size()), std::move(routes));
    }
    return out;
}
}

namespace show::route6
{
std::optional<Code> RouteStat::route6_code() const { return route::kindOf(entry->source).code6; }
types::IPPrefix RouteStat::route6_prefix() const { return types::IPPrefix(entry->prefix, entry->length); }
uint32_t RouteStat::route6_distance() const { return entry->adminDistance; }
uint64_t RouteStat::route6_metric() const { return entry->metric; }

std::optional<types::IPAddress> RouteStat::route6_next_hop() const
{
    if (!entry->nextHops[0].nextHop) return std::nullopt;
    return types::IPAddress(*entry->nextHops[0].nextHop);
}

interface::InterfaceKey RouteStat::route6_interface() const { return entry->nextHops[0].iface; }

std::vector<RouteStat> routesOf(core::VirtualRouter& vrf)
{
    std::vector<RouteStat> out;

    // Read under the table's guard; the rows borrow an entry the show's guard keeps alive.
    const auto table = vrf.getRib().bestRoutes6();
    std::vector<const core::RibEntry<__uint128_t>*> entries;
    for (const core::RibEntry<__uint128_t>* entry : table)
        if (!entry->empty()) entries.push_back(entry);
    std::ranges::sort(entries, [](const auto* a, const auto* b) { return std::tie(a->prefix, a->length) < std::tie(b->prefix, b->length); });

    out.reserve(entries.size());
    for (const auto* e : entries) out.emplace_back(e);
    return out;
}
}

namespace show::routesummary
{
// Connected and static come first, then the protocols by name and process.
Summary summaryOf(core::Global& global)
{
    Summary out;
    core::VirtualRouter* vrf = global.getRoutingInstance();
    if (!vrf) return out;

    struct Count
    {
        uint32_t subnets = 0;
        uint64_t memory = 0;
        std::set<std::pair<uint32_t, uint8_t>> networks;
    };
    // Keyed by the source and the process that installed the routes.
    std::map<std::tuple<int, std::string, uint64_t>, Count> counts;
    for (const core::RibEntry<uint32_t>* entry : vrf->getRib().bestRoutes4())
    {
        const core::RibEntry<uint32_t>& e = *entry;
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
        std::string source = std::get<1>(key);
        if (std::get<2>(key) != 0) source += " " + std::to_string(std::get<2>(key));
        const auto networks = static_cast<uint32_t>(c.networks.size());
        out.networks += networks;
        out.subnets += c.subnets;
        out.memory += c.memory;
        out.sources.emplace_back(std::move(source), networks, c.subnets, c.memory);
    }
    return out;
}
}
