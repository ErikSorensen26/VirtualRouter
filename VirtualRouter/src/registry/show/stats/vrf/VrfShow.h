/**
 * @file VrfShow.h
 * @brief One VRF as `show vrf` reads it.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_VRF_SHOW_H
#define SHOW_VRF_SHOW_H

#include <string>
#include <vector>

#include "interface/configs/InterfaceType.hpp"
#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"

namespace core
{
class VirtualRouter;
}

namespace show::vrf
{
/**
 * @brief One VRF as `show vrf` reads it; member names are the ones vrf.xml spells.
 *
 * The routing instance owns it and Global's stat lists it; each prop reads the live instance when a format asks.
 */
struct Vrf : StatBase<Vrf>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /// @brief Describes @p owner, the routing instance that holds this stat.
    explicit Vrf(core::VirtualRouter& owner) : owner(owner) {}

    std::string vrf_name() const;
    const std::string vrf_default_rd{};                 ///< Empty: the router has no route distinguishers.
    std::string vrf_protocols() const;                  ///< The enabled address families, comma-separated, e.g. "ipv4,ipv6".
    interface::InterfaceKey vrf_interface() const;      ///< The first interface by name; empty when the VRF has none.
    std::string vrf_extra_interfaces() const;           ///< One interface per line, for the rest.

private:
    // The VRF's interfaces in name order, read from the interface registries.
    std::vector<interface::InterfaceKey> interfaceNames() const;

    core::VirtualRouter& owner;
};
}

#endif // SHOW_VRF_SHOW_H
