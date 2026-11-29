/**
 * @file OspfInterfaceShow.h
 * @brief The stat of one OSPF interface, apart from the rest of `OspfShow.h` as the neighbor's is.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_OSPF_INTERFACE_SHOW_H
#define SHOW_OSPF_INTERFACE_SHOW_H

#include <cstdint>

#include "types/IPAddress.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/data/Stat.hpp"

namespace routing::ospf
{
class OspfInterfaceBase;
}

namespace show::ospf
{
/// @brief config::OspfNetworkType, in declaration order, printed by its label.
enum class NetworkType : uint8_t
{
    BROADCAST [[= utils::Label{"broadcast"}]],
    NON_BROADCAST [[= utils::Label{"non-broadcast"}]],
    POINT_TO_MULTIPOINT [[= utils::Label{"point-to-multipoint"}]],
    POINT_TO_MULTIPOINT_BROADCAST [[= utils::Label{"point-to-multipoint-broadcast"}]],
    POINT_TO_POINT [[= utils::Label{"point-to-point"}]]
};

/// @brief What an interface reports for itself on its segment, printed by its label.
enum class IfState : uint8_t
{
    DOWN [[= utils::Label{"down"}]],
    P2P [[= utils::Label{"p2p"}]],
    DR [[= utils::Label{"dr"}]],
    BDR [[= utils::Label{"bdr"}]],
    DROTHER [[= utils::Label{"drother"}]]
};

/// @brief One OSPF-enabled interface as a format reads it; every prop reads the live routing::ospf::OspfInterfaceBase.
struct Interface : StatBase<Interface>
{
    /// @brief Describes the interface @p owner, which must outlive the stat.
    explicit Interface(routing::ospf::OspfInterfaceBase& owner) : owner(owner) {}

    interface::InterfaceKey if_name() const;   ///< The transmit interface; empty for a virtual link with no resolved transit path.
    types::IPPrefix if_address() const;        ///< The transmit address with its prefix length.
    types::IPv4Address if_area() const;
    NetworkType if_network_type() const;
    IfState if_state() const;                  ///< Combined from the network type and the DR/BDR election.
    uint32_t if_cost() const;
    uint8_t if_priority() const;
    uint32_t if_peers() const;                 ///< Neighbors on the interface.

private:
    routing::ospf::OspfInterfaceBase& owner;
};
}

#endif // SHOW_OSPF_INTERFACE_SHOW_H
