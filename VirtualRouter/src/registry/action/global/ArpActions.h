/**
 * @file ArpActions.h
 * @brief Actions bound from the ARP `clear`, `show` and `debug` grammar branches.
 * @ingroup ACTION
 */

#ifndef ARP_ACTIONS_H
#define ARP_ACTIONS_H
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

// clear arp-cache [A.B.C.D | interface <interface> | vrf WORD [A.B.C.D]]: the three filters are mutually exclusive.
namespace action
{
struct [[= config::TupleSchema{}]] ClearArpCache
{
    std::optional<types::IPAddress> address{};
    std::optional<::interface::InterfaceKey> iface{};
    std::optional<std::string> vrf{};
    bool operator==(const ClearArpCache&) const = default;
};
}

// clear ip arp A.B.C.D: clears one dynamic entry by address; "poll" is a separate simple entry.
namespace action
{
struct [[= config::TupleSchema{}]] ClearIpArp
{
    std::optional<types::IPAddress> address{};
    bool operator==(const ClearIpArp&) const = default;
};
}

// show arp [<interface> [detail]]: the interface filter and detail flag are independent.
namespace action
{
struct [[= config::TupleSchema{}]] ShowArp
{
    std::optional<::interface::InterfaceKey> iface{};
    bool detail{};
    bool operator==(const ShowArp&) const = default;
};
}

#define ARP_ACTION_LIST(X, T) \
    /* clear arp-cache / clear ip arp */ \
    COMPLEX_ACTION(X, T, CLEAR_ARP_CACHE, ClearArpCache) \
    COMPLEX_ACTION(X, T, CLEAR_IP_ARP, ClearIpArp) \
    SIMPLE_ACTION(X, T, CLEAR_IP_ARP_POLL) \
    \
    /* debug arp */ \
    SIMPLE_ACTION(X, T, DEBUG_ARP_ADJACENCY) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_APPLICATION) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_DATABASE) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_DYNAMIC) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_ERROR) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_HA) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_INTERFACE) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_RETRY) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_STATIC) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_SUBBLOCKING) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_TABLE) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_TIMER) \
    SIMPLE_ACTION(X, T, DEBUG_ARP_ALL) \
    \
    /* show arp -- bare form */ \
    COMPLEX_ACTION(X, T, SHOW_ARP, ShowArp) \
    SHOW_ACTION(X, T, SHOW_ARP_SUMMARY, "arp-summary") \
    SHOW_ACTION(X, T, SHOW_ARP_APPLICATION, "arp-application") \
    SHOW_ACTION(X, T, SHOW_ARP_TRAFFIC_DETAIL, "arp-traffic-detail") \
    SHOW_ACTION(X, T, SHOW_ARP_VRF_DETAIL, "arp-vrf-detail") \
    \
    /* show ip arp -- IP ARP table form */ \
    SHOW_ACTION(X, T, SHOW_IP_ARP, "ip-arp") \
    SHOW_ACTION(X, T, SHOW_IP_ARP_SUMMARY, "ip-arp-summary") \
    SHOW_ACTION(X, T, SHOW_IP_ARP_DETAIL_VRF, "ip-arp-detail-vrf") \
    SHOW_ACTION(X, T, SHOW_IP_ARP_STATISTICS_VRF, "ip-arp-statistics-vrf") \

DEFINE_ACTION_REGISTRY(ArpActions, cli::Context, ARP_ACTION_LIST)
#undef ARP_ACTION_LIST

#endif
#endif // ARP_ACTIONS_H
