/**
 * @file EigrpInterfaceShow.h
 * @brief The stat of one EIGRP interface, kept apart from the process stat so the interface can own it.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_EIGRP_INTERFACE_SHOW_H
#define SHOW_EIGRP_INTERFACE_SHOW_H

#include <atomic>
#include <cstdint>

#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace show::eigrp
{
/// @brief One EIGRP interface as a format reads it; member names are the ones eigrp-interfaces.xml spells.
struct Interface : StatBase<Interface>
{
    explicit Interface(interface::InterfaceKey key) : if_name(key) {}

    /// @brief Serves no format on its own: it is only reached through the process stat's interfaces traversal, and a stat that lists nothing would claim every show.
    static constexpr bool serves(uint32_t) { return false; }

    const interface::InterfaceKey if_name; ///< The interface EIGRP runs on.
    std::atomic<uint32_t> if_peers{0};     ///< Adjacencies up on this interface.
    std::atomic<uint32_t> if_srtt{0};      ///< Mean of those adjacencies' SRTT, in milliseconds.
};
static_assert(refl::threadSafeMembers<Interface>(), "an Interface stat member must be const, an atomic, or a StatList");
}

#endif // SHOW_EIGRP_INTERFACE_SHOW_H
