/**
 * @file RouteShow.h
 * @brief The rows Global's stat lists for `show ip route`, `show ipv6 route` and `show ip route summary`.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_ROUTE_SHOW_H
#define SHOW_ROUTE_SHOW_H

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "utils/RCU.hpp"
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/data/Stat.hpp"

namespace core
{
class Global;
class VirtualRouter;
template <typename AddrType> struct RibEntry;
}

namespace show::route
{
/// @brief The code `show ip route` prints for a route's source, by its label.
enum class Code : uint8_t
{
    C [[= utils::Label{"C"}]],
    S [[= utils::Label{"S"}]],
    D [[= utils::Label{"D"}]],
    EX [[= utils::Label{"EX"}]],
    O [[= utils::Label{"O"}]],
    B [[= utils::Label{"B"}]],
    R [[= utils::Label{"R"}]],
    ND [[= utils::Label{"ND"}]]
};

/// @brief The OSPF route kind printed beside the code, by its label.
enum class Subtype : uint8_t
{
    IA [[= utils::Label{"IA"}]],
    E2 [[= utils::Label{"E2"}]],
    N2 [[= utils::Label{"N2"}]]
};

/// @brief The protocol that installed a route, by its label, so a format can keep one protocol's routes.
enum class Source : uint8_t
{
    CONNECTED [[= utils::Label{"CONNECTED"}]],
    STATIC [[= utils::Label{"STATIC"}]],
    EIGRP [[= utils::Label{"EIGRP"}]],
    OSPF [[= utils::Label{"OSPF"}]],
    BGP [[= utils::Label{"BGP"}]],
    RIP [[= utils::Label{"RIP"}]],
    DYNAMIC [[= utils::Label{"DYNAMIC"}]]
};

/// @brief One route as a row of the routing table: a view of the RIB's own published best entry.
struct RouteStat : StatBase<RouteStat>
{
    explicit RouteStat(const core::RibEntry<uint32_t>* entry) : entry(entry) {}

    std::optional<Code> route_code() const;       ///< Unset (printed empty) for an unknown source.
    std::optional<Subtype> route_subtype() const; ///< Unset for a route with no OSPF kind.
    std::optional<Source> route_source() const;   ///< Every OSPF kind reads as OSPF and every EIGRP kind as EIGRP; unset when unknown.
    bool route_best() const;               ///< True for a candidate default route, which the format flags with `*`.
    types::IPPrefix route_prefix() const;
    bool route_connected() const;          ///< True when the first next hop is directly connected.
    uint32_t route_distance() const;       ///< Administrative distance.
    uint64_t route_metric() const;
    std::optional<types::IPAddress> route_next_hop() const; ///< Unset for a directly connected route.
    const uint32_t route_age = 0;          ///< Seconds; 0 because the RIB does not time-stamp its entries.
    interface::InterfaceKey route_interface() const;
    std::string route_extra_hops() const;  ///< One "[AD/metric] via gateway, interface" line per further equal-cost next hop.

private:
    const core::RibEntry<uint32_t>* const entry;
};

/**
 * @brief The routes of one classful network, which the format prints under a "is subnetted" heading.
 *
 * Holds no guard of its own: the guard the caller holds for the whole show is what keeps alive every RIB entry its
 * routes point at.
 */
struct NetworkStat : StatBase<NetworkStat>
{
public:
    /**
     * @brief Builds the group of one classful network.
     *
     * @param network The group's heading prefix.
     * @param masks   Distinct prefix lengths among the routes.
     * @param routes  The group's routes, sorted by prefix.
     */
    NetworkStat(std::optional<types::IPPrefix> network, uint32_t masks, std::vector<RouteStat> routes)
        : net_network(network), net_variably_subnetted(masks > 1), net_subnets(static_cast<uint32_t>(routes.size())),
          net_masks(masks), net_routes(std::move(routes)) {}

    const std::optional<types::IPPrefix> net_network; ///< The classful network when the subnets differ in length, else the first subnet's prefix; unset for the bare default route.
    const bool net_variably_subnetted;
    const uint32_t net_subnets;
    const uint32_t net_masks;           ///< Distinct prefix lengths among the subnets.
    const std::vector<RouteStat> net_routes;
};

/// @brief The next hop of @p vrf's IPv4 default route; unset when there is none or it is directly connected.
std::optional<types::IPAddress> gatewayOf(core::VirtualRouter& vrf);

/// @brief @p vrf's best IPv4 routes grouped by classful network; with @p address, only the route a packet to it takes.
std::vector<NetworkStat> networksOf(core::VirtualRouter& vrf, const types::IPv4Address* address);
}

namespace show::route6
{
/// @brief The code `show ipv6 route` prints for a route's source, by its label.
enum class Code : uint8_t
{
    C [[= utils::Label{"C"}]],
    S [[= utils::Label{"S"}]],
    D [[= utils::Label{"D"}]],
    EX [[= utils::Label{"EX"}]],
    O [[= utils::Label{"O"}]],
    OI [[= utils::Label{"OI"}]],
    OE2 [[= utils::Label{"OE2"}]],
    ON2 [[= utils::Label{"ON2"}]],
    B [[= utils::Label{"B"}]],
    R [[= utils::Label{"R"}]],
    ND [[= utils::Label{"ND"}]]
};

/**
 * @brief One IPv6 route as a row of `show ipv6 route`: a view of the RIB's own published best entry.
 *
 * Holds no guard of its own: the guard the caller holds for the whole show is what keeps the entry alive while it is
 * read.
 */
struct RouteStat : StatBase<RouteStat>
{
    explicit RouteStat(const core::RibEntry<__uint128_t>* entry) : entry(entry) {}

    std::optional<Code> route6_code() const;  ///< Unset (printed empty) for an unknown source.
    types::IPPrefix route6_prefix() const;
    uint32_t route6_distance() const;       ///< Administrative distance.
    uint64_t route6_metric() const;
    std::optional<types::IPAddress> route6_next_hop() const; ///< Unset for a directly connected route.
    interface::InterfaceKey route6_interface() const;

private:
    const core::RibEntry<__uint128_t>* const entry;
};

/// @brief @p vrf's best IPv6 routes in prefix order.
std::vector<RouteStat> routesOf(core::VirtualRouter& vrf);
}

namespace show::routesummary
{
/// @brief One route source's line of `show ip route summary`.
struct SourceStat : StatBase<SourceStat>
{
    SourceStat(std::string source, uint32_t networks, uint32_t subnets, uint64_t memory)
        : src_route_source(std::move(source)), src_networks(networks), src_subnets(subnets), src_memory(memory) {}

    const std::string src_route_source; ///< "connected", "static", "ospf 1", ...
    const uint32_t src_networks;        ///< Distinct classful networks the source's routes fall in.
    const uint32_t src_subnets;         ///< Routes.
    const uint32_t src_replicates = 0;  ///< The RIB keeps no replicated routes.
    const uint32_t src_overhead = 0;    ///< Bytes; the RIB does not account overhead apart from the routes.
    const uint64_t src_memory;          ///< Bytes the routes take.
};

/// @brief The default VRF's IPv4 table counted by the source that installed each route.
struct Summary
{
    std::vector<SourceStat> sources;
    uint32_t networks = 0;
    uint32_t subnets = 0;
    uint64_t memory = 0;
};

/// @brief Counts the default VRF's IPv4 routes now.
Summary summaryOf(core::Global& global);
}

#endif // SHOW_ROUTE_SHOW_H
