/**
 * @file NdpActions.h
 * @brief Actions bound from the IPv6 ND/neighbor `clear`, `show` and `debug` grammar branches.
 * @ingroup ACTION
 */

#ifndef NDP_ACTIONS_H
#define NDP_ACTIONS_H
#if 0 // temporarily disabled: handler functions not yet implemented

#include <cstdint>
#include <optional>
#include <string>

#include "registry/action/ActionBuilder.hpp"
#include "registry/TupleSchema.hpp"
#include "cli/modes/Context.hpp"
#include "registry/show/ShowRenderer.h"
#include "types/IPAddress.h"
#include "interface/configs/InterfaceType.hpp"

// clear ipv6 nd destination|on-link prefix|router [vrf <table name/id>]: all three share the same VRF filter shape.
namespace action
{
struct [[= config::TupleSchema{}]] ClearIpv6NdVrf
{
    std::optional<std::string> vrf{};
    bool operator==(const ClearIpv6NdVrf&) const = default;
};
}

// clear ipv6 neighbors [<interface> [X:X:X:X::X | statistics]] [vrf <interface> ...]: interface, address and statistics filters are independent.
namespace action
{
struct [[= config::TupleSchema{}]] ClearIpv6Neighbors
{
    std::optional<::interface::InterfaceKey> iface{};
    std::optional<types::IPv6Address> address{};
    bool statistics{};
    std::optional<std::string> vrf{};
    bool operator==(const ClearIpv6Neighbors&) const = default;
};
}

#define NDP_ACTION_LIST(X, T) \
    /* clear ipv6 nd / clear ipv6 neighbors */ \
    COMPLEX_ACTION(X, T, CLEAR_IPV6_ND_DESTINATION, ClearIpv6NdVrf) \
    COMPLEX_ACTION(X, T, CLEAR_IPV6_ND_ON_LINK_PREFIX, ClearIpv6NdVrf) \
    COMPLEX_ACTION(X, T, CLEAR_IPV6_ND_ROUTER, ClearIpv6NdVrf) \
    COMPLEX_ACTION(X, T, CLEAR_IPV6_NEIGHBORS, ClearIpv6Neighbors) \
    \
    /* debug ipv6 nd */ \
    SIMPLE_ACTION(X, T, DEBUG_IPV6_ND) \
    SIMPLE_ACTION(X, T, DEBUG_IPV6_ND_HA_PROFILING) \
    \
    /* show ipv6 neighbors */ \
    SHOW_ACTION(X, T, SHOW_IPV6_NEIGHBORS, "ipv6-neighbors") \
    SHOW_ACTION(X, T, SHOW_IPV6_ND_DESTINATION, "ipv6-nd-destination") \
    SHOW_ACTION(X, T, SHOW_IPV6_ND_ON_LINK_PREFIX, "ipv6-nd-on-link-prefix") \
    SHOW_ACTION(X, T, SHOW_IPV6_ND_INTERFACE_VRF, "ipv6-nd-interface-vrf") \

DEFINE_ACTION_REGISTRY(NdpActions, cli::Context, NDP_ACTION_LIST)
#undef NDP_ACTION_LIST

#endif
#endif // NDP_ACTIONS_H
