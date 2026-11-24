/**
 * @file OspfActions.h
 * @brief Actions bound from the OSPF `clear`, `show` and `debug` grammar branches.
 * @ingroup ACTION
 */

#ifndef OSPF_ACTIONS_H
#define OSPF_ACTIONS_H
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

// clear ip ospf ... counters neighbor [WORD|A.B.C.D] [<interface> [WORD|A.B.C.D]]: hostname/router-id and the interface filter are independent.
namespace action
{
struct [[= config::TupleSchema{}]] ClearOspfCountersNeighbor
{
    std::optional<::interface::InterfaceKey> iface{};
    std::optional<std::string> hostname{};
    std::optional<types::IPAddress> routerId{};
    bool operator==(const ClearOspfCountersNeighbor&) const = default;
};
}

// clear ip ospf ... traffic [<interface>]: the interface filter is optional.
namespace action
{
struct [[= config::TupleSchema{}]] ClearOspfTraffic
{
    std::optional<::interface::InterfaceKey> iface{};
    bool operator==(const ClearOspfTraffic&) const = default;
};
}

// debug ip ospf ... flood [<1-99>|<1300-1999>] [detail]: an optional ACL filter plus an independent detail flag.
namespace action
{
struct [[= config::TupleSchema{}]] DebugOspfFlood
{
    std::optional<uint16_t> accessList{};
    bool detail{};
    bool operator==(const DebugOspfFlood&) const = default;
};
}

// debug ip ospf ... lsa-generation|lsa-maxaging [<1-199>|<1300-2699>]: ACL-filterable, no detail flag.
namespace action
{
struct [[= config::TupleSchema{}]] DebugOspfLsa
{
    std::optional<uint16_t> accessList{};
    bool operator==(const DebugOspfLsa&) const = default;
};
}

// debug ip ospf ... spf external|inter|intra [<1-99>|<1300-1999>]: DebugOspfAcl shape, shared by all three SPF phases.
namespace action
{
struct [[= config::TupleSchema{}]] DebugOspfSpfPhase
{
    std::optional<uint16_t> accessList{};
    bool operator==(const DebugOspfSpfPhase&) const = default;
};
}

// debug ip ospf ... rib local|redistribution [<1-199>|<1300-2699>] [detail]: DebugOspfAclDetail shape.
namespace action
{
struct [[= config::TupleSchema{}]] DebugOspfRibDetail
{
    std::optional<uint16_t> accessList{};
    bool detail{};
    bool operator==(const DebugOspfRibDetail&) const = default;
};
}

// debug ip ospf ... rib global [<1-99>|<1300-1999>]: DebugOspfAcl shape, no detail flag.
namespace action
{
struct [[= config::TupleSchema{}]] DebugOspfRibGlobal
{
    std::optional<uint16_t> accessList{};
    bool operator==(const DebugOspfRibGlobal&) const = default;
};
}

#define OSPF_ACTION_LIST(X, T) \
    /* clear ip ospf / clear ospfv3 -- shared leaves */ \
    COMPLEX_ACTION(X, T, CLEAR_OSPF_COUNTERS_NEIGHBOR, ClearOspfCountersNeighbor) \
    SIMPLE_ACTION(X, T, CLEAR_OSPF_EVENTS) \
    SIMPLE_ACTION(X, T, CLEAR_OSPF_FORCE_SPF) \
    SIMPLE_ACTION(X, T, CLEAR_OSPF_PROCESS) \
    SIMPLE_ACTION(X, T, CLEAR_OSPF_REDISTRIBUTION) \
    COMPLEX_ACTION(X, T, CLEAR_OSPF_TRAFFIC, ClearOspfTraffic) \
    SIMPLE_ACTION(X, T, CLEAR_OSPF_RIB) \
    \
    /* debug ip ospf / debug ospfv3 -- shared leaves, mainstream operator surface */ \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_ADJ) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_EVENTS) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_FLOOD, DebugOspfFlood) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_HELLO) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_LSA_GENERATION, DebugOspfLsa) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_LSA_MAXAGING, DebugOspfLsa) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_MONITOR) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_NSF) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_NSR) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_PACKET) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_RETRANSMISSION) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_RIB_GLOBAL, DebugOspfRibGlobal) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_RIB_LOCAL, DebugOspfRibDetail) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_RIB_REDISTRIBUTION, DebugOspfRibDetail) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_SPF_EXTERNAL, DebugOspfSpfPhase) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_SPF_INTER, DebugOspfSpfPhase) \
    COMPLEX_ACTION(X, T, DEBUG_OSPF_SPF_INTRA, DebugOspfSpfPhase) \
    SIMPLE_ACTION(X, T, DEBUG_OSPF_SPF_STATISTIC) \
    \
    /* show ip ospf -- OSPFv2 formats */ \
    SHOW_ACTION(X, T, SHOW_OSPF_SUMMARY, "ospf-ip") \
    SHOW_ACTION(X, T, SHOW_OSPF_BORDER_ROUTERS, "ip-ospf-border-routers") \
    SHOW_ACTION(X, T, SHOW_OSPF_DATABASE, "ip-ospf-database") \
    SHOW_ACTION(X, T, SHOW_OSPF_DATABASE_ROUTER, "ip-ospf-database-router") \
    SHOW_ACTION(X, T, SHOW_OSPF_DATABASE_SUMMARY, "ip-ospf-database-summary") \
    SHOW_ACTION(X, T, SHOW_OSPF_DATABASE_OPAQUE, "ip-ospf-database-opaque") \
    SHOW_ACTION(X, T, SHOW_OSPF_INTERFACE, "ip-ospf-interface-brief") \
    SHOW_ACTION(X, T, SHOW_OSPF_NEIGHBOR, "ip-ospf-neighbor-detail") \
    SHOW_ACTION(X, T, SHOW_OSPF_RIB, "ip-ospf-rib") \
    SHOW_ACTION(X, T, SHOW_OSPF_STATISTICS, "ip-ospf-statistics") \
    SHOW_ACTION(X, T, SHOW_OSPF_SUMMARY_ADDRESS, "ip-ospf-summary-address") \
    SHOW_ACTION(X, T, SHOW_OSPF_TIMERS, "ip-ospf-timers") \
    SHOW_ACTION(X, T, SHOW_OSPF_TOPOLOGY, "ip-ospf-topology") \
    SHOW_ACTION(X, T, SHOW_OSPF_TOPOLOGY_INFO, "ip-ospf-topology-info") \
    SHOW_ACTION(X, T, SHOW_OSPF_TRAFFIC, "ip-ospf-traffic") \
    SHOW_ACTION(X, T, SHOW_OSPF_MAX_METRIC, "ip-ospf-max-metric") \
    SHOW_ACTION(X, T, SHOW_OSPF_LS_DISTRIBUTION, "ip-ospf-ls-distribution") \
    SHOW_ACTION(X, T, SHOW_OSPF_NSF, "ip-ospf-nsf") \
    SHOW_ACTION(X, T, SHOW_OSPF_NSR, "ip-ospf-nsr") \
    SHOW_ACTION(X, T, SHOW_OSPF_LINKS, "ip-ospf-links") \
    \
    /* show ospfv3 -- OSPFv3 formats */ \
    SHOW_ACTION(X, T, SHOW_OSPFV3_FLOOD_LIST, "ospfv3-flood-list") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_REQUEST_LIST, "ospfv3-request-list") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_RETRANSMISSION_LIST, "ospfv3-retransmission-list") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_GRACEFUL_RESTART, "ospfv3-graceful-restart") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_SUMMARY_PREFIX, "ospfv3-summary-prefix") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_STATISTIC_DETAIL, "ospfv3-statistic-detail") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_TOPOLOGY_DETAIL, "ospfv3-topology-detail") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_TOPOLOGY_PREFIXES, "ospfv3-topology-prefixes") \
    SHOW_ACTION(X, T, SHOW_OSPFV3_NEIGHBOR, "ospfv3-vrf-neighbor") \

DEFINE_ACTION_REGISTRY(OspfActions, cli::Context, OSPF_ACTION_LIST)
#undef OSPF_ACTION_LIST

#endif
#endif // OSPF_ACTIONS_H
