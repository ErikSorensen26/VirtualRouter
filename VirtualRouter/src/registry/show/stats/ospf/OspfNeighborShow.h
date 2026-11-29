/**
 * @file OspfNeighborShow.h
 * @brief The stat of one OSPF neighbor, apart from the rest of `OspfShow.h` so the neighbor itself can hold it.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_OSPF_NEIGHBOR_SHOW_H
#define SHOW_OSPF_NEIGHBOR_SHOW_H

#include <cstdint>
#include <string>

#include "types/IPAddress.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/data/Stat.hpp"

namespace routing::ospf
{
class Neighbor;
}

namespace show::ospf
{
/// @brief routing::ospf::Neighbor::Role, in declaration order, printed by its label.
enum class Role : uint8_t
{
    SLAVE [[= utils::Label{"slave"}]],
    MASTER [[= utils::Label{"master"}]],
    NONE [[= utils::Label{"none"}]]
};

/// @brief One OSPF neighbor as a format reads it; every prop reads the live routing::ospf::Neighbor.
struct Neighbor : StatBase<Neighbor>
{
    /// @brief A row for the neighbor @p owner, which must outlive the stat.
    explicit Neighbor(routing::ospf::Neighbor& owner) : owner(owner) {}

    types::IPAddress neighbor_address() const;
    types::IPv4Address neighbor_router_id() const;
    types::IPv4Address neighbor_area() const;
    interface::InterfaceKey neighbor_interface() const; ///< The transmit interface; empty for a virtual link with no resolved transit path.
    uint32_t neighbor_mtu() const;                      ///< Bytes, as advertised in its DBD packets.
    std::string neighbor_state() const;                 ///< The adjacency state as a show spells it ("2WAY" cannot be an enumerator).
    Role neighbor_role() const;
    uint8_t neighbor_priority() const;
    types::IPv4Address neighbor_dr() const;             ///< Unspecified when the neighbor declares none.
    types::IPv4Address neighbor_bdr() const;            ///< Unspecified when the neighbor declares none.

private:
    routing::ospf::Neighbor& owner;
};
}

#endif // SHOW_OSPF_NEIGHBOR_SHOW_H
