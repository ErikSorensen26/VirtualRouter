/**
 * @file RouteShow.h
 * @brief The stat `show ip route` hands its format (show/formats/ip-route.xml).
 */

#ifndef SHOW_ROUTE_SHOW_H
#define SHOW_ROUTE_SHOW_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "registry/show/ShowBuilder.hpp"

namespace core
{
class Global;
}

namespace show::route
{
/// @brief One route as a row of the routing table.
struct RouteStat : StatBase<RouteStat>
{
    RouteStat() = default;

    std::string code;             ///< "C", "S", "D", "O", "B", ...
    std::string subtype;          ///< "IA", "E2", ... for the OSPF kinds; empty otherwise.
    std::string best = "false";   ///< "true" marks a candidate default route, which the format flags with `*`.
    std::string prefix;           ///< "192.168.1.0/24".
    std::string connected = "false";
    std::string distance;
    std::string metric;
    std::string next_hop;         ///< Empty for a directly connected route.
    std::string age;              ///< Empty: the RIB does not time-stamp its entries.
    std::string interface;
    std::string extra_hops;       ///< One "[AD/metric] via gateway, interface" line per further equal-cost next hop.
};

/// @brief The routes of one classful network, which the format prints under a "is subnetted" heading.
struct NetworkStat : StatBase<NetworkStat>
{
    NetworkStat() = default;

    std::string network;            ///< "10.0.0.0/8" when the subnets differ in length, else the common "192.168.1.0/24".
    std::string variably_subnetted = "false";
    uint32_t subnets = 0;
    uint32_t masks = 0;
    std::vector<RouteStat> routes;
};

/**
 * @brief The default VRF's IPv4 routing table as `show ip route` reads it.
 *
 * Built per command rather than held by Global, for the reason @ref show::interfaces::Stat is.
 */
class Stat : public StatRoot<Stat, core::Global>
{
public:
    /**
     * @brief Reads the table once.
     *
     * @param only    When set, keeps one protocol's routes ("connected", "ospf", ...).
     * @param address When set, keeps only the route a packet to it would take: the longest prefix that holds it.
     */
    explicit Stat(core::Global& global, const std::optional<std::string>& only = std::nullopt,
                  const std::optional<uint32_t>& address = std::nullopt);

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ip-route"); }

    std::string gateway() const { return gateway_; }
    std::string gateway_network() const { return gateway_.empty() ? std::string{} : "0.0.0.0"; }
    std::vector<NetworkStat> networks() const { return networks_; }

private:
    std::string gateway_;
    std::vector<NetworkStat> networks_;
};
}

namespace show::route6
{
/// @brief One IPv6 route as a row of `show ipv6 route`.
struct RouteStat : StatBase<RouteStat>
{
    RouteStat() = default;

    std::string code;
    std::string prefix;     ///< "2001:db8::/64".
    std::string distance;
    std::string metric;
    std::string next_hop;   ///< Empty for a directly connected route.
    std::string interface;
};

/// @brief The default VRF's IPv6 routing table; built per command, as @ref show::route::Stat is.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ipv6-route"); }

    std::vector<RouteStat> routes() const { return routes_; }

private:
    std::vector<RouteStat> routes_;
};
}

namespace show::routesummary
{
/// @brief One route source's line of `show ip route summary`.
struct SourceStat : StatBase<SourceStat>
{
    SourceStat() = default;

    std::string route_source;   ///< "connected", "static", "ospf 1", ...
    uint32_t networks = 0;      ///< Distinct classful networks the source's routes fall in.
    uint32_t subnets = 0;       ///< Routes.
    uint32_t replicates = 0;
    uint32_t overhead = 0;
    uint64_t memory = 0;        ///< Bytes the routes take.
};

/// @brief The IPv4 table counted by the source that installed each route; built per command.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ip-route-summary"); }

    std::string table_name() const { return "default"; }
    std::string table_id() const { return "0x0"; }
    std::string maximum_paths() const;
    std::vector<SourceStat> sources() const { return sources_; }
    uint32_t total_networks() const { return networks_; }
    uint32_t total_subnets() const { return subnets_; }
    uint32_t total_replicates() const { return 0; }
    uint32_t total_overhead() const { return 0; }
    uint64_t total_memory() const { return memory_; }

private:
    std::vector<SourceStat> sources_;
    uint32_t networks_ = 0;
    uint32_t subnets_ = 0;
    uint64_t memory_ = 0;
};
}

#endif // SHOW_ROUTE_SHOW_H
