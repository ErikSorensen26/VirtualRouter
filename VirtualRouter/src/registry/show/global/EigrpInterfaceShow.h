/**
 * @file EigrpInterfaceShow.h
 * @brief The stat of one EIGRP interface, kept apart from the process stat so the interface can own it.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_EIGRP_INTERFACE_SHOW_H
#define SHOW_EIGRP_INTERFACE_SHOW_H

#include <cstdint>

#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace routing::eigrp
{
class EigrpInterface;
}

namespace show::eigrp
{
/// @brief One EIGRP interface as a format reads it; member names are the ones eigrp-interfaces.xml spells.
struct Interface : StatBase<Interface>
{
    /// @param owner The interface this stat describes; must outlive the stat.
    explicit Interface(routing::eigrp::EigrpInterface& owner) : owner(owner) {}

    interface::InterfaceKey if_name() const; ///< The interface EIGRP runs on.
    uint32_t if_peers() const;               ///< Adjacencies up on this interface.
    uint32_t if_srtt() const;                ///< Mean of those adjacencies' SRTT, in milliseconds.

private:
    routing::eigrp::EigrpInterface& owner;
};
static_assert(refl::threadSafeMembers<Interface>(), "an Interface stat member must be const, an atomic, or a StatList");
}

#endif // SHOW_EIGRP_INTERFACE_SHOW_H
