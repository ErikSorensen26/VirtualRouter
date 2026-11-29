/**
 * @file EigrpActions.h
 * @brief Actions bound from the EIGRP `clear`, `show` and `debug` grammar branches.
 * @ingroup ACTION
 */

#ifndef EIGRP_ACTIONS_H
#define EIGRP_ACTIONS_H
#if 0 // temporarily disabled: handler functions not yet implemented

#include <cstdint>
#include <optional>

#include "registry/action/ActionBuilder.hpp"
#include "registry/TupleSchema.hpp"
#include "cli/modes/Context.hpp"
#include "registry/show/ShowRenderer.h"
#include "types/IPAddress.h"
#include "types/EnumBitMap.hpp"
#include "interface/configs/InterfaceType.hpp"

// clear eigrp neighbors [<interface>] [soft]; all members are independently
// optional, same as PrivilegedActions.h's `clear neighbor`.
namespace action
{
struct [[= config::TupleSchema{}]] ClearNeighbor
{
    std::optional<::interface::InterfaceKey> iface{};
    bool soft{};
    bool operator==(const ClearNeighbor&) const = default;
};
}

// debug eigrp address-family
namespace action
{
struct [[= config::TupleSchema{}]] DebugEigrpPrefix
{
    types::IPPrefix prefix{};
    bool operator==(const DebugEigrpPrefix&) const = default;
};
}

// debug eigrp address-family
namespace action
{
struct [[= config::TupleSchema{}]] DebugEigrpNeighbor
{
    std::optional<types::IPAddress> neighbor{};
    bool operator==(const DebugEigrpNeighbor&) const = default;
};
}

/**
 * @brief Packet kinds `debug eigrp packets` can be narrowed to; several combine on one line.
 *
 * `detail` is a child of each kind in the grammar rather than a kind of its
 * own, so it is a bit here too and ORs onto whichever kinds were named.
 */
enum class EigrpDebugPacket
{
    SIA_QUERY,
    SIA_REPLY,
    ACK,
    ALL,
    HELLO,
    QUERY,
    REPLY,
    REQUEST,
    RETRY,
    STUB,
    TERSE,
    UPDATE,
    DETAIL,
    COUNT
};

/// @brief `debug eigrp transmit` events; several combine on one line, same as EigrpDebugPacket.
enum class EigrpDebugTransmit
{
    ACK,
    BUILD,
    DETAIL,
    LINK,
    PACKETIZE,
    PEERDOWN,
    SIA,
    STARTUP,
    STRANGE,
    COUNT
};

namespace action
{
struct [[= config::TupleSchema{}]] ShowEigrpEvents
{
    uint32_t start{};
    std::optional<uint32_t> end{};
    bool reverse{};
    bool operator==(const ShowEigrpEvents&) const = default;
};
}

#define EIGRP_ACTION_LIST(X, T) \
    /* clear eigrp */ \
    COMPLEX_ACTION(X, T, CLEAR_NEIGHBORS, ClearNeighbor) \
    SIMPLE_ACTION(X, T, CLEAR_EVENTS) \
    SIMPLE_ACTION(X, T, CLEAR_PERF_STATS) \
    \
    /* debug eigrp address-family ipv4 */ \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_IPV4) \
    COMPLEX_ACTION(X, T, DEBUG_EIGRP_PREFIX, DebugEigrpPrefix) \
    COMPLEX_ACTION(X, T, DEBUG_EIGRP_NEIGHBOR, DebugEigrpNeighbor) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_NOTIFICATIONS) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_SUMMARY) \
    \
    /* debug eigrp neighbors [static] */ \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_NEIGHBORS) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_NEIGHBORS_STATIC) \
    \
    /* debug eigrp packets [<kind>...] [detail] */ \
    COMPLEX_ACTION(X, T, DEBUG_EIGRP_PACKETS, types::EnumBitMap<EigrpDebugPacket>) \
    \
    /* debug eigrp transmit [<event>...] */ \
    COMPLEX_ACTION(X, T, DEBUG_EIGRP_TRANSMIT, types::EnumBitMap<EigrpDebugTransmit>) \
    \
    /* debug eigrp fsm / nsf / spath / timers / frr */ \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_FSM) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_NSF) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_SPATH) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_TIMERS) \
    SIMPLE_ACTION(X, T, DEBUG_EIGRP_FRR) \
    \
    /* show eigrp ipv4/ipv6 -- accounting/interfaces/timers/traffic/events are AF-split formats; perf-stats, neighbors and the events filters are not */ \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV4_ACCOUNTING, "eigrp-ipv4-accounting") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV6_ACCOUNTING, "eigrp-ipv6-accounting") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV4_INTERFACES, "eigrp-ipv4-interfaces") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV6_INTERFACES, "eigrp-ipv6-interfaces") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV4_TIMERS, "eigrp-ipv4-timers") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV6_TIMERS, "eigrp-ipv6-timers") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV4_TRAFFIC, "eigrp-ipv4-traffic") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV6_TRAFFIC, "eigrp-ipv6-traffic") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV4_EVENTS, "eigrp-ipv4-events") \
    SHOW_ACTION(X, T, SHOW_EIGRP_IPV6_EVENTS, "eigrp-ipv6-events") \
    SHOW_ACTION(X, T, SHOW_EIGRP_NEIGHBORS, "eigrp-vrf-neighbors") \
    SHOW_ACTION(X, T, SHOW_EIGRP_PERF_STATS, "eigrp-perf-stats") \
    SHOW_ACTION(X, T, SHOW_EIGRP_EVENTS_ERRMSG, "eigrp-events-filter") \
    SHOW_ACTION(X, T, SHOW_EIGRP_EVENTS_SIA, "eigrp-events-filter") \
    SHOW_ACTION(X, T, SHOW_EIGRP_EVENTS_TYPE, "eigrp-events-filter") \
    COMPLEX_ACTION(X, T, SHOW_EIGRP_EVENTS_RANGE, ShowEigrpEvents) \

DEFINE_ACTION_REGISTRY(EigrpActions, cli::Context, EIGRP_ACTION_LIST)
#undef EIGRP_ACTION_LIST

#endif
#endif // EIGRP_ACTIONS_H
