/**
 * @file BgpActions.h
 * @brief Actions bound from the BGP `clear`, `show` and `debug` grammar branches.
 * @ingroup ACTION
 */

#ifndef BGP_ACTIONS_H
#define BGP_ACTIONS_H
#if 0 // temporarily disabled: handler functions not yet implemented

#include <cstdint>
#include <optional>
#include <string>

#include "registry/action/ActionBuilder.hpp"
#include "registry/TupleSchema.hpp"
#include "cli/modes/Context.hpp"
#include "registry/show/ShowRenderer.h"
#include "types/IPAddress.h"
#include "types/EnumBitMap.hpp"

// clear bgp ... soft [in [prefix-filter] | out]; "soft" alone means both directions.
namespace action
{
struct [[= config::TupleSchema{}]] ClearBgpSoft
{
    bool in{};
    bool out{};
    bool prefixFilter{};
    bool operator==(const ClearBgpSoft&) const = default;
};
}

// clear bgp ... peer-group WORD [soft ...]: the peer-group name is typed before the entry's own keyword's children.
namespace action
{
struct [[= config::TupleSchema{}]] ClearBgpPeerGroup
{
    std::string name{};
    bool operator==(const ClearBgpPeerGroup&) const = default;
};
}

// clear bgp ... update-group [<1-4294967295> | A.B.C.D | X:X:X:X::X]: all three selectors are optional alternatives.
namespace action
{
struct [[= config::TupleSchema{}]] ClearBgpUpdateGroup
{
    std::optional<uint32_t> index{};
    std::optional<types::IPAddress> neighbor{};
    bool operator==(const ClearBgpUpdateGroup&) const = default;
};
}

// clear bgp ... flap-statistics [A.B.C.D/nn | filter-list <1-500> | regexp LINE]: the three filters are mutually exclusive.
namespace action
{
struct [[= config::TupleSchema{}]] ClearBgpFlapStatistics
{
    std::optional<types::IPPrefix> prefix{};
    std::optional<uint16_t> filterList{};
    std::optional<std::string> regexp{};
    bool operator==(const ClearBgpFlapStatistics&) const = default;
};
}

// clear bgp ... rpki server A.B.C.D|X:X:X:X::X port <1-65535> [reset-only].
namespace action
{
struct [[= config::TupleSchema{}]] ClearBgpRpkiServer
{
    types::IPAddress address{};
    uint16_t port{};
    bool resetOnly{};
    bool operator==(const ClearBgpRpkiServer&) const = default;
};
}

// debug bgp ... updates [<1-199>|<1300-2699>] [in|out|events]: the ACL filter and direction are independent.
namespace action
{
struct [[= config::TupleSchema{}]] DebugBgpUpdates
{
    std::optional<uint16_t> accessList{};
    bool in{};
    bool out{};
    bool events{};
    bool operator==(const DebugBgpUpdates&) const = default;
};
}

// debug bgp ipv4|ipv6 A.B.C.D|X:X:X:X::X updates [<1-199>|<1300-2699>]: neighbor-scoped update debugging.
namespace action
{
struct [[= config::TupleSchema{}]] DebugBgpNeighborUpdates
{
    types::IPAddress neighbor{};
    std::optional<uint16_t> accessList{};
    bool operator==(const DebugBgpNeighborUpdates&) const = default;
};
}

// debug bgp ... add-path [<1-199>|<1300-2699>]: additional-path events, optionally ACL-filtered.
namespace action
{
struct [[= config::TupleSchema{}]] DebugBgpAddPath
{
    std::optional<uint16_t> accessList{};
    bool operator==(const DebugBgpAddPath&) const = default;
};
}

// debug bgp ... import updates [<1-199>|<1300-2699>]: import events have no filter, import updates can be ACL-filtered.
namespace action
{
struct [[= config::TupleSchema{}]] DebugBgpImportUpdates
{
    std::optional<uint16_t> accessList{};
    bool operator==(const DebugBgpImportUpdates&) const = default;
};
}

/// @brief `debug bgp events` sub-topics; several combine on one line.
enum class BgpDebugEvent
{
    ENCAP,
    NEXTHOP,
    OVERLAY,
    RPKI,
    UPDATE_SOURCE,
    COUNT
};

#define BGP_ACTION_LIST(X, T) \
    /* clear bgp */ \
    COMPLEX_ACTION(X, T, CLEAR_BGP_SOFT, ClearBgpSoft) \
    SIMPLE_ACTION(X, T, CLEAR_BGP_SLOW) \
    SIMPLE_ACTION(X, T, CLEAR_BGP_INTERNAL) \
    SIMPLE_ACTION(X, T, CLEAR_BGP_EXTERNAL) \
    SIMPLE_ACTION(X, T, CLEAR_BGP_ALL) \
    COMPLEX_ACTION(X, T, CLEAR_BGP_PEER_GROUP, ClearBgpPeerGroup) \
    COMPLEX_ACTION(X, T, CLEAR_BGP_UPDATE_GROUP, ClearBgpUpdateGroup) \
    COMPLEX_ACTION(X, T, CLEAR_BGP_FLAP_STATISTICS, ClearBgpFlapStatistics) \
    SIMPLE_ACTION(X, T, CLEAR_BGP_TABLE_MAP) \
    COMPLEX_ACTION(X, T, CLEAR_BGP_RPKI_SERVER, ClearBgpRpkiServer) \
    \
    /* debug bgp */ \
    COMPLEX_ACTION(X, T, DEBUG_BGP_UPDATES, DebugBgpUpdates) \
    COMPLEX_ACTION(X, T, DEBUG_BGP_IPV4_NEIGHBOR_UPDATES, DebugBgpNeighborUpdates) \
    COMPLEX_ACTION(X, T, DEBUG_BGP_IPV6_NEIGHBOR_UPDATES, DebugBgpNeighborUpdates) \
    SIMPLE_ACTION(X, T, DEBUG_BGP_KEEPALIVES) \
    COMPLEX_ACTION(X, T, DEBUG_BGP_ADD_PATH, DebugBgpAddPath) \
    SIMPLE_ACTION(X, T, DEBUG_BGP_DIVERSE_PATH) \
    SIMPLE_ACTION(X, T, DEBUG_BGP_IMPORT_EVENTS) \
    COMPLEX_ACTION(X, T, DEBUG_BGP_IMPORT_UPDATES, DebugBgpImportUpdates) \
    SIMPLE_ACTION(X, T, DEBUG_BGP_INTERNAL) \
    SIMPLE_ACTION(X, T, DEBUG_BGP_RANGE) \
    COMPLEX_ACTION(X, T, DEBUG_BGP_EVENTS, types::EnumBitMap<BgpDebugEvent>) \
    \
    /* show bgp -- mainstream operator surface */ \
    SHOW_ACTION(X, T, SHOW_BGP_SUMMARY, "bgp-summary") \
    SHOW_ACTION(X, T, SHOW_BGP_ALL, "bgp-all") \
    SHOW_ACTION(X, T, SHOW_BGP_DETAIL, "bgp-detail") \
    SHOW_ACTION(X, T, SHOW_BGP_NEIGHBORS, "bgp-neighbors") \
    SHOW_ACTION(X, T, SHOW_BGP_SESSIONS, "bgp-sessions") \
    SHOW_ACTION(X, T, SHOW_BGP_INSTANCES, "bgp-instances") \
    SHOW_ACTION(X, T, SHOW_BGP_UPDATE_GROUP, "bgp-update-group") \
    SHOW_ACTION(X, T, SHOW_BGP_UPDATE_SOURCES, "bgp-update-sources") \
    SHOW_ACTION(X, T, SHOW_BGP_PEER_TEMPLATE, "bgp-peer-template") \
    SHOW_ACTION(X, T, SHOW_BGP_LABELS, "bgp-labels") \
    SHOW_ACTION(X, T, SHOW_BGP_NEXTHOPS, "bgp-nexthops") \
    SHOW_ACTION(X, T, SHOW_BGP_RIB_FAILURE, "bgp-rib-failure") \
    SHOW_ACTION(X, T, SHOW_BGP_CLUSTER_IDS, "bgp-cluster-ids") \
    SHOW_ACTION(X, T, SHOW_BGP_REPLICATION, "bgp-replication") \
    SHOW_ACTION(X, T, SHOW_BGP_GRACEFUL_RELOAD, "bgp-graceful-reload") \
    SHOW_ACTION(X, T, SHOW_BGP_FLAP_STATISTICS, "bgp-all-flap-statistics") \
    SHOW_ACTION(X, T, SHOW_BGP_BESTPATH_COMPARE, "bgp-bestpath-compare") \
    SHOW_ACTION(X, T, SHOW_BGP_NEIGHBORS_ADVERTISED_COUNT, "bgp-neighbors-advertised-count") \
    SHOW_ACTION(X, T, SHOW_BGP_PROCESS_VRF_ALL, "bgp-process-vrf-all") \

DEFINE_ACTION_REGISTRY(BgpActions, cli::Context, BGP_ACTION_LIST)
#undef BGP_ACTION_LIST

#endif
#endif // BGP_ACTIONS_H
