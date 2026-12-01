/**
 * @file OspfShow.h
 * @brief The stat of an OSPF process as the `show ip ospf` formats read it.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_OSPF_SHOW_H
#define SHOW_OSPF_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/router/OspfRegistry.h"
#include "routing/ospf/area/Area.h"
#include "registry/show/stats/ospf/OspfDatabaseShow.h"
#include "registry/show/stats/ospf/OspfInterfaceShow.h"
#include "registry/show/stats/ospf/OspfNeighborShow.h"
#include "registry/show/stats/global/ProtocolsShow.h"
#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"

namespace routing::ospf
{
class Neighbor;
class OspfProcess;
struct Ospfv3Instance;
}

namespace show::ospf
{
/// @brief One OSPF process as a format reads it; the process's own values are read from the live routing::ospf::OspfProcess.
struct Ospf : StatRoot<Ospf, config::OspfRegistry>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /**
     * @brief Builds the stat of one OSPF process.
     *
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

/// @brief One OSPFv3 instance as the `show ospfv3` formats read it.
struct Ospfv3 : StatBase<Ospfv3>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /// @brief Describes the instance @p owner, which must outlive the stat.
    explicit Ospfv3(routing::ospf::Ospfv3Instance& owner) : owner(owner) {}

    StatRefs<Ospf> processes() const; ///< The instance's address-family processes, IPv4 first.

private:
    routing::ospf::Ospfv3Instance& owner;
};
}

#endif // SHOW_OSPF_SHOW_H
