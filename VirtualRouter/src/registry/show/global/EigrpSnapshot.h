/**
 * @file EigrpSnapshot.h
 * @brief Everything EIGRP's topology snapshot is made of on the show side; delete this, EigrpSnapshot.cpp and the lines tagged `snapshot` when the table is read some other way.
 * @ingroup SHOW_GLOBAL
 *
 * The topology table belongs to the process queue, so a show cannot read it where it lives. The process copies it on
 * its own queue (EigrpSnapshot.cpp) straight into the structs below, which are show structs like any other: a format
 * reads them by the member names declared here, which are the names eigrp-topology.xml spells. There is no second
 * row type to convert from.
 */

#ifndef SHOW_EIGRP_SNAPSHOT_H
#define SHOW_EIGRP_SNAPSHOT_H

#include <cstdint>
#include <functional>
#include <vector>

#include <IPAddress.h>
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace show::eigrp
{
/// @brief Where a path to a prefix comes from; printed as the member is spelled.
enum class PathOrigin : uint8_t
{
    connected, ///< The prefix is local, so no neighbor stands behind the path.
    learned,   ///< A neighbor advertised the prefix.
    COUNT,
};

/// @brief DUAL's state for a prefix; printed as the member is spelled. No command writes it, so it has no CLI word.
enum class TopoState : uint8_t
{
    passive, ///< DUAL has a successor and is not computing.
    active,  ///< DUAL is querying neighbors for the prefix.
    COUNT,
};

/// @brief One path to a prefix as the topology listing reads it.
struct PathStat : StatBase<PathStat>
{
    PathStat() = default;

    PathOrigin path_origin = PathOrigin::learned; ///< Whether the path is local or learned from a neighbor.
    types::IPAddress path_via;                    ///< The neighbor behind the path; unset when the path is connected.
    uint64_t path_fd = 0;                         ///< Composite metric through this path.
    uint64_t path_rd = 0;                         ///< Distance the neighbor reported for the prefix; 0 when connected.
    interface::InterfaceKey path_interface;       ///< The interface the path was learned on.
};

/// @brief One prefix of the topology table.
struct PrefixStat : StatBase<PrefixStat>
{
    PrefixStat() = default;

    types::IPPrefix topology_prefix;               ///< The prefix the entry is for.
    TopoState topology_state = TopoState::passive; ///< Passive or active.
    uint32_t topology_successors = 0;              ///< How many of the paths are successors.
    uint64_t topology_fd = 0;                      ///< Best feasible distance across the successors; 0 when there is none.
    std::vector<PathStat> paths;                   ///< Successors and feasible successors, lowest feasible distance first.
};

/// @brief The topology table and the router id it was taken under, copied together so they always agree.
struct Topology : StatBase<Topology>
{
    Topology() = default;

    types::IPv4Address router_id;         ///< The router id the process held when the copy was taken.
    std::vector<PrefixStat> topology;     ///< Every prefix, sorted by prefix.
};

/// @brief Takes a topology copy on the process queue and blocks until it has; set once by the process that owns the stat.
using TopologyReader = std::function<Topology()>;
}

#endif // SHOW_EIGRP_SNAPSHOT_H
