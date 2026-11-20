/**
 * @file OspfShow.h
 * @brief The stats `show ip ospf` formats read: one per neighbor, one per interface, and the process itself.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_OSPF_SHOW_H
#define SHOW_OSPF_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <IPAddress.h>
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/router/OspfRegistry.h"
#include "routing/ospf/area/Area.h"
#include "registry/show/global/OspfDatabaseShow.h"
#include "registry/show/global/OspfNeighborShow.h"
#include "registry/show/global/ProtocolsShow.h"
#include "registry/show/ShowBuilder.hpp"

namespace routing::ospf
{
class Neighbor;
class OspfInterfaceBase;
class OspfProcess;
}

namespace show::ospf
{
/// @brief config::OspfNetworkType, in declaration order, printed by its label.
enum class NetworkType : uint8_t
{
    BROADCAST [[= show::Label{"broadcast"}]],
    NON_BROADCAST [[= show::Label{"non-broadcast"}]],
    POINT_TO_MULTIPOINT [[= show::Label{"point-to-multipoint"}]],
    POINT_TO_MULTIPOINT_BROADCAST [[= show::Label{"point-to-multipoint-broadcast"}]],
    POINT_TO_POINT [[= show::Label{"point-to-point"}]],
    COUNT
};

/// @brief What an interface reports for itself on its segment, printed by its label.
enum class IfState : uint8_t
{
    DOWN [[= show::Label{"down"}]],
    P2P [[= show::Label{"p2p"}]],
    DR [[= show::Label{"dr"}]],
    BDR [[= show::Label{"bdr"}]],
    DROTHER [[= show::Label{"drother"}]],
    COUNT
};

/// @brief One OSPF-enabled interface as a format reads it; every prop reads the live routing::ospf::OspfInterfaceBase.
struct Interface : StatBase<Interface>
{
    /// @param owner The interface this row describes; must outlive the stat.
    explicit Interface(routing::ospf::OspfInterfaceBase& owner) : owner(owner) {}

    interface::InterfaceKey if_name() const;   ///< Empty for a virtual link.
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

/// @brief One OSPF process as a format reads it; the process's own values are read from the live routing::ospf::OspfProcess.
struct Ospf : StatRoot<Ospf, config::OspfRegistry>
{
    /**
     * @param owner The process this stat describes; must outlive the stat.
     * @param reg   The process's registry; must outlive the stat.
     */
    Ospf(routing::ospf::OspfProcess& owner, config::OspfRegistry& reg) : StatRoot(reg), owner(owner) {}

    types::AddressFamily family() const;       ///< IPv4 or IPv6.
    std::string vrf() const;                   ///< The VRF the process runs in; the default VRF is spelled "default".
    uint32_t process_id() const;
    types::IPv4Address router_id() const;      ///< Unspecified until the process settles on one.
    std::string router_type() const;           ///< The border roles combined: "ABR", "ASBR", "ABR and ASBR", or "internal".
    StatRefs<Neighbor> neighbors() const;   ///< Every neighbor of the process, borrowed from the rows their adjacencies own.
    StatRefs<Interface> interfaces() const; ///< Every OSPF-enabled interface, borrowed from the rows the interfaces own.

    /// @brief Every LS type's group of every area, each carrying its area: the rows `show ip ospf database` lists under a heading.
    std::vector<ospfdb::TypeStat> areas() const;


    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        return {ProtocolStat("ospf " + std::to_string(process_id()), router_id(), router_type())};
    }

private:
    routing::ospf::OspfProcess& owner;
};
}

#endif // SHOW_OSPF_SHOW_H
