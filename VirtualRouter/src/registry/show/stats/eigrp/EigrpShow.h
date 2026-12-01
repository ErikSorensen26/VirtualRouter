/**
 * @file EigrpShow.h
 * @brief The stats `show eigrp` formats read: one per adjacency, one per prefix and path, and the process itself.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_EIGRP_SHOW_H
#define SHOW_EIGRP_SHOW_H

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/router/EigrpRegistry.h"
#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"
#include "registry/show/data/StatReflection.hpp"
#include "registry/show/stats/eigrp/EigrpInterfaceShow.h"
#include "registry/show/stats/eigrp/EigrpNeighborShow.h"
#include "registry/show/stats/global/ProtocolsShow.h"

namespace routing::eigrp
{
class Eigrp;
class Neighbor;
struct RouteInfo;
struct TopologyEntry;
}

namespace show::eigrp
{
/// @brief Where a path to a prefix comes from, printed by its label.
enum class PathOrigin : uint8_t
{
    CONNECTED [[= utils::Label{"connected"}]], ///< The prefix is local, so no neighbor stands behind the path.
    LEARNED [[= utils::Label{"learned"}]]     ///< A neighbor advertised the prefix.
};

/// @brief DUAL's state for a prefix, printed by its label. No command writes it, so it has no CLI word.
enum class TopoState : uint8_t
{
    PASSIVE [[= utils::Label{"passive"}]], ///< DUAL has a successor and is not computing.
    ACTIVE [[= utils::Label{"active"}]]   ///< DUAL is querying neighbors for the prefix.
};

/// @brief One path to a prefix, read from the topology entry's route through @p via; member names are the ones eigrp-topology.xml spells.
struct PathStat : StatBase<PathStat>
{
    /**
     * @brief Builds the row of one path to a prefix.
     *
     * @param via   The key the route is held under in the topology entry's routesBySource; the route itself does not record it.
     * @param route The route held under @p via; both live in the same map node, which must outlive the row.
     */
    PathStat(const types::IPAddress& via, const routing::eigrp::RouteInfo& route) : via(via), route(route) {}

    types::IPAddress path_via() const { return via; } ///< The neighbor behind the path.
    PathOrigin path_origin() const;         ///< Connected for a route the topology holds as CONNECTED, learned otherwise.
    uint64_t path_fd() const;               ///< Composite metric through this path.
    uint64_t path_rd() const;               ///< Distance the neighbor reported for the prefix; 0 when connected.
    interface::InterfaceKey path_interface() const; ///< The interface the path was learned on.

private:
    const types::IPAddress& via;
    const routing::eigrp::RouteInfo& route;
};

/// @brief One prefix of the topology table, read from its live TopologyEntry.
struct PrefixStat : StatBase<PrefixStat>
{
    /// @brief A row for the topology entry @p entry, which must outlive the row.
    explicit PrefixStat(const routing::eigrp::TopologyEntry& entry) : entry(entry) {}

    types::IPPrefix topology_prefix() const;
    TopoState topology_state() const;
    uint32_t topology_successors() const;   ///< How many of the paths are successors.
    uint64_t topology_fd() const;           ///< Best feasible distance across the successors; 0 when there is none.

    /// @brief Successors and feasible successors, lowest feasible distance first.
    std::vector<PathStat> paths() const;

private:
    const routing::eigrp::TopologyEntry& entry;
};

/// @brief One EIGRP process as a format reads it; the registry it was built from stays reachable through registry().
struct Eigrp : StatRoot<Eigrp, config::EigrpRegistry>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /**
     * @brief Builds the stat of the process configured by @p reg.
     * @param owner  The process this stat describes; must outlive the stat.
     * @param reg    The process's configuration registry; must outlive the stat.
     * @param af     The address family the process runs; fixed for its life.
     * @param as     The autonomous system number; fixed for its life.
     */
    Eigrp(routing::eigrp::Eigrp& owner, config::EigrpRegistry& reg, types::AddressFamily af, uint32_t as)
        : StatRoot(reg), family(af), as_number(as), owner(owner) {}

    Eigrp(const Eigrp&) = delete;
    Eigrp& operator=(const Eigrp&) = delete;

    const types::AddressFamily family;           ///< IPv4 or IPv6.
    const uint32_t as_number;                    ///< The autonomous system number.
    std::string vrf() const;                     ///< The VRF the process runs in; the default VRF is spelled "default".
    types::IPv4Address router_id() const;        ///< The process's router id, configured or auto-selected.
    StatTraverse<&config::EigrpRegistry::AF_INTERFACE, Interface> interfaces; ///< The interfaces EIGRP runs on, read through the registry's af-interface list.

    /// @brief Up adjacencies, newest first, read from the process's neighbor tables; each row is borrowed from the rtp Neighbor that owns it.
    StatRefs<Neighbor> neighbors() const;

    /// @brief Every prefix of the topology table, sorted by prefix, read from the live topology entries.
    std::vector<PrefixStat> topology() const;

    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        return {ProtocolStat("eigrp " + std::to_string(as_number), router_id(), {})};
    }

private:
    routing::eigrp::Eigrp& owner;
};
static_assert(refl::threadSafeMembers<Eigrp>(), "an Eigrp stat member must be const, an atomic, a StatTraverse or a StatView");
}

#endif // SHOW_EIGRP_SHOW_H
