/**
 * @file BgpRegistry.h
 * @brief BGP configuration registry: scope, neighbor, AF, and transport settings.
 * @ingroup BGP
 */

#ifndef BGP_REGISTRY_H
#define BGP_REGISTRY_H

#include <string>
#include "types/IPAddress.h"

#include "interface/configs/InterfaceType.hpp"
#include "registry/config/policy/PolicyTypes.hpp"
#include "types/EnumBitMap.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "registry/schema/EnumSchema.hpp"
#include "registry/config/ConfigTypes.hpp"
#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"

namespace routing::bgp { class BgpProcess; class Neighbor; class NeighborAf; struct AfInstanceBase; }

namespace config
{
enum class BgpSlowPeerMode { STATIC, DYNAMIC, DYNAMIC_PERMANENT };
}

namespace config
{
enum class BgpConnectionMode { ACTIVE, PASSIVE };
}

namespace config
{
enum class BgpLocalAsProps : uint8_t
{
    NO_PREPEND = 0b001,
    REPLACE_AS = 0b010,
    DUAL_AS = 0b100
};
}

namespace config
{
/**
 * @brief Shared transport parameters inherited by BGP scope and neighbor sessions.
 * @ingroup BGP
 */
struct BgpTransportBaseRegistry : public Registry<BgpTransportBaseRegistry>
{
    using ContextTypes = Contexts<routing::bgp::Neighbor>;
    [[= config::CB{}]] AtomicField<uint16_t> KEEPALIVE_INTERVAL{60};
    [[= config::CB{}]] AtomicField<uint16_t> HOLDTIME{180};
    [[= config::CB{}]] OptionalAtomicField<uint16_t> MINIMUM_HOLDTIME;
    [[= config::CB{}]] AtomicField<bool> TRANSPORT_PATH_MTU_DISCOVERY{false};
};
}

namespace config
{
/**
 * @brief Shared address-family parameters inherited by BGP scope and neighbor AF configs.
 * @ingroup BGP
 */
struct BgpAfBaseRegistry : public Registry<BgpAfBaseRegistry>
{
    using ContextTypes = Contexts<routing::bgp::NeighborAf, routing::bgp::AfInstanceBase>;
    AtomicField<bool> ADDITIONAL_PATHS_INSTALL{false};
    [[= config::CB{}]] AtomicField<bool> ADDITIONAL_PATHS_RECEIVE{false};
    [[= config::CB{}]] AtomicField<bool> ADDITIONAL_PATHS_SEND{false};
    [[= config::CB{}]] AtomicField<bool> ADDITIONAL_PATHS_SELECT_ALL{false};
    [[= config::CB{}]] AtomicField<bool> ADDITIONAL_PATHS_SELECT_BACKUP{false};
    [[= config::CB{}]] OptionalAtomicField<uint8_t> ADDITIONAL_PATHS_SELECT_BEST;
    [[= config::CB{}]] AtomicField<bool> ADDITIONAL_PATHS_SELECT_BEST_EXTERNAL{false};
    [[= config::CB{}]] AtomicField<bool> ADDITIONAL_PATHS_SELECT_GROUP_BEST{false};
    [[= config::CB{}]] AtomicField<bool> DEFAULT_ORIGINATE{false};
    ValueField<std::string> DEFAULT_ORIGINATE_ROUTE_MAP;
    ValueField<config::PolicyDistributeList> DISTRIBUTE_LIST_IN;
    ValueField<config::PolicyDistributeList> DISTRIBUTE_LIST_OUT;
    [[= config::CB{}]] OptionalAtomicField<config::BgpSlowPeerMode> SLOW_PEER_MODE;
    [[= config::CB{}]] AtomicField<bool> SLOW_PEER_DETECTION{false};
    [[= config::CB{}]] AtomicField<uint16_t> SLOW_PEER_DETECTION_THRESHOLD{300};
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpRemovePrivateAs
{
    bool all{};
    bool replaceAs{};
    bool operator==(const BgpRemovePrivateAs&) const = default;
};
}

namespace config
{
/**
 * @brief Per-neighbor, per-address-family BGP configuration fields.
 * @ingroup BGP
 */
struct BgpNeighborRegistry : public Registry<BgpNeighborRegistry>
{
    using ContextTypes = Contexts<routing::bgp::NeighborAf>;
    RegistryContainer<config::BgpAfBaseRegistry> AF_BASE;
    [[= config::CB{}]] AtomicField<bool> ACTIVATE{false};
    [[= config::CB{}]] AtomicField<bool> ADVERTISE_DIVERSE_PATH_BACKUP{false};
    [[= config::CB{}]] AtomicField<bool> ADVERTISE_DIVERSE_PATH_MPATH{false};
    ValueField<std::string> ADVERTISE_MAP;
    ValueField<std::string> ADVERTISE_MAP_EXIST_CONDITION;
    ValueField<std::string> ADVERTISE_MAP_NON_EXIST_CONDITION;
    [[= config::CB{}]] AtomicField<uint16_t> ADVERTISE_INTERVAL{30};
    [[= config::CB{}]] AtomicField<bool> ALLOWAS_IN{false};
    [[= config::CB{}]] OptionalAtomicField<uint8_t> ALLOWAS_IN_OCCURANCES;
    AtomicField<bool> ANNOUNCE_RPKI_STATE{false};
    [[= config::CB{}]] AtomicField<bool> ORF_BOTH{false};
    [[= config::CB{}]] AtomicField<bool> ORF_RECEIVE{false};
    [[= config::CB{}]] AtomicField<bool> ORF_SEND{false};
    ValueField<std::string> DISTRIBUTE_LIST_IN;
    OptionalAtomicField<interface::InterfaceKey> DISTRIBUTE_LIST_IN_INTERFACE;
    ValueField<std::string> DISTRIBUTE_LIST_OUT;
    OptionalAtomicField<interface::InterfaceKey> DISTRIBUTE_LIST_OUT_INTERFACE;
    AtomicField<bool> DMZLINK_BW{false};
    ValueField<std::string> FILTER_LIST_IN;
    ValueField<std::string> FILTER_LIST_OUT;
    [[= config::CB{}]] ValueField<std::string> INHERIT_PEER_POLICY;
    [[= config::CB{}]] OptionalAtomicField<uint32_t> MAXIMUM_PREFIX;
    [[= config::CB{}]] OptionalAtomicField<uint8_t> MAXIMUM_PREFIX_THRESHOLD;
    [[= config::CB{}]] OptionalAtomicField<uint16_t> MAXIMUM_PREFIX_RESTART;
    [[= config::CB{}]] AtomicField<bool> MAXIMUM_PREFIX_WARNING_ONLY{false};
    [[= config::CB{}]] AtomicField<bool> NEXT_HOP_SELF{false};
    [[= config::CB{}]] AtomicField<bool> NEXT_HOP_SELF_ALL{false};
    [[= config::CB{}]] AtomicField<bool> NEXT_HOP_UNCHANGED{false};
    ValueField<std::string> PREFIX_LIST_IN;
    ValueField<std::string> PREFIX_LIST_OUT;
    [[= config::CB{}]] ValueField<BgpRemovePrivateAs> REMOVE_PRIVATE_AS;
    ValueField<std::string> ROUTE_MAP_IN;
    ValueField<std::string> ROUTE_MAP_OUT;
    [[= config::CB{}]] AtomicField<bool> ROUTE_REFLECTOR_CLIENT{false};
    AtomicField<bool> ROUTE_SERVER_CLIENT{false};
    ValueField<std::string> ROUTE_SERVER_CLIENT_CONTEXT;
    [[= config::CB{}]] AtomicField<bool> SEND_COMMUNITY{false};
    [[= config::CB{}]] AtomicField<bool> SEND_COMMUNITY_BOTH{false};
    [[= config::CB{}]] AtomicField<bool> SEND_COMMUNITY_EXTENDED{false};
    [[= config::CB{}]] AtomicField<bool> SEND_COMMUNITY_STANDARD{false};
    [[= config::CB{}]] AtomicField<bool> SEND_LABEL{false};
    [[= config::CB{}]] AtomicField<bool> SEND_LABEL_EXPLICIT_NULL{false};
    [[= config::CB{}]] AtomicField<bool> SOFT_RECONFIGURATION{false};
    AtomicField<bool> TRANSLATE_UPDATE_MULTICAST{false};
    AtomicField<bool> TRANSLATE_UPDATE_UNICAST{false};
    ValueField<std::string> UNSUPPRESS_MAP;
    [[= config::CB{}]] ValueField<uint16_t> WEIGHT;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpPathAttribute
{
    uint8_t start{};
    uint8_t end{};
    bool inbound{};
    bool operator==(const BgpPathAttribute&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpLocalAs
{
    uint32_t as{};
    types::EnumBitMap<config::BgpLocalAsProps> props{};
    bool operator==(const BgpLocalAs&) const = default;
};
}

namespace config
{
/**
 * @brief Session-level BGP neighbor configuration fields (transport, timers, auth, path attributes).
 * @ingroup BGP
 */
struct BgpNeighborSessionRegistry : public Registry<BgpNeighborSessionRegistry>
{
    using ContextTypes = Contexts<routing::bgp::Neighbor>;
    RegistryContainer<config::BgpTransportBaseRegistry> BGP_BASE;
    ValueField<std::string> DESCRIPTION;
    [[= config::CB{}]] AtomicField<bool> DISABLE_CONNECTION_CHECK{false};
    AtomicField<bool> EBGP_MULTIHOP{false};
    AtomicField<uint8_t> EBGP_MAX_HOP_COUNT{1};
    AtomicField<bool> FALL_OVER{false};
    AtomicField<bool> FALL_OVER_BFD{false};
    AtomicField<bool> FALL_OVER_BFD_CHECK_CONTROL_PLANE_FAILURE{false};
    AtomicField<bool> FALL_OVER_BFD_MULTI_HOP{false};
    AtomicField<bool> FALL_OVER_BFD_SINGLE_HOP{false};
    ValueField<std::string> FALL_OVER_ROUTE_MAP;
    OptionalAtomicField<bool> HAMODE_GRACEFUL_RESTART;
    [[= config::CB{}]] ValueField<std::string> INHERIT_PEER_SESSION;
    [[= config::CB{}]] ValueField<BgpLocalAs> LOCAL_AS;
    ValueField<std::string> PASSWORD;
    [[= config::CB{}]] ListField<BgpPathAttribute> PATH_ATTRIBUTE_DISCARD;
    [[= config::CB{}]] ListField<BgpPathAttribute> PATH_ATTRIBUTE_TREAT_AS_WITHDRAW;
    [[= config::CB{}]] ValueField<std::string> PEER_GROUP;
    [[= config::CB{}]] OptionalAtomicField<uint32_t> REMOTE_AS;
    [[= config::CB{}]] AtomicField<bool> SHUTDOWN{false};
    [[= config::CB{}]] OptionalAtomicField<BgpConnectionMode> TRANSPORT_CONNECTION_MODE;
    [[= config::CB{}]] AtomicField<bool> TRANSPORT_MULTI_SESSION{false};
    AtomicField<bool> TTL_SEC{false};
    AtomicField<uint8_t> TTL_SEC_HOP{1};
    [[= config::CB{}]] OptionalAtomicField<interface::InterfaceKey> UPDATE_SOURCE;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpAggregateAddress
{
    types::IPPrefix prefix{};
    IgnoreCompare<std::string> advertiseMap{};
    IgnoreCompare<bool> asConfedSet{};
    IgnoreCompare<bool> asSet{};
    IgnoreCompare<std::string> attributeMap{};
    IgnoreCompare<std::string> routeMap{};
    IgnoreCompare<bool> summaryOnly{};
    IgnoreCompare<std::string> suppressMap{};
    bool operator==(const BgpAggregateAddress&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpDistanceRange
{
    uint8_t distance{};
    types::IPPrefix prefix{};
    IgnoreCompare<std::string> list{};
    bool operator==(const BgpDistanceRange&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpNetwork
{
    types::IPPrefix prefix{};
    bool backdoor{};
    std::string routeMap{};
    bool operator==(const BgpNetwork&) const = default;
};
}

namespace config
{
/**
 * @brief Process-level BGP address-family configuration fields (network statements, redistribution, best-path).
 * @ingroup BGP
 */
struct BgpAddressFamilyRegistry : public Registry<BgpAddressFamilyRegistry>
{
    using ContextTypes = Contexts<routing::bgp::AfInstanceBase>;
    RegistryContainer<config::BgpAfBaseRegistry> AF_BASE;
    [[= config::CB{}]] ListField<BgpAggregateAddress> AGGREGATE_ADDRESS;
    [[= config::CB{}]] AtomicField<uint16_t> BGP_AGGREGATE_TIMER{30};
    [[= config::CB{}]] AtomicField<bool> BGP_BEST_PATH_IGP_METRIC_IGNORE{false};
    AtomicField<bool> BGP_BEST_PATH_PREFIX_VALIDATE_ALLOW_INVALID{false};
    AtomicField<bool> BGP_DMZLINK_BW{false};
    ValueField<std::string> BGP_INJECT_MAP;
    ValueField<std::string> BGP_INJECT_MAP_EXIST_MAP;
    AtomicField<bool> BGP_INJECT_MAP_COPY_ATTRIBUTES{false};
    ValueField<std::string> BGP_NEXT_HOP_ROUTE_MAP;
    AtomicField<bool> BGP_NEXT_HOP_TRIGGER{false};
    AtomicField<uint16_t> BGP_NEXT_HOP_TRIGGER_DELAY{5};
    AtomicField<bool> BGP_NEXT_HOP_TRACKING{true};
    AtomicField<bool> BGP_RECURSIVE_HOST{true};
    AtomicField<bool> BGP_REDISTRIBUTE_INTERNAL{false};
    AtomicField<bool> BGP_ROUTE_MAP_PRIORITY{false};
    AtomicField<bool> BGP_SOFT_RECONFIG_BACKUP{false};
    OptionalAtomicField<uint32_t> DEFAULT_METRIC;
    [[= config::CB{}]] ListField<BgpDistanceRange> DISTANCE_RANGE;
    [[= config::CB{}]] AtomicField<uint8_t> DISTANCE_BGP_EXTERNAL{20};
    [[= config::CB{}]] AtomicField<uint8_t> DISTANCE_BGP_INTERNAL{200};
    [[= config::CB{}]] AtomicField<uint8_t> DISTANCE_BGP_LOCAL{200};
    [[= config::CB{}]] AtomicField<uint8_t> DISTANCE_MBGP_EXTERNAL{20};
    [[= config::CB{}]] AtomicField<uint8_t> DISTANCE_MBGP_INTERNAL{200};
    [[= config::CB{}]] AtomicField<uint8_t> DISTANCE_MBGP_LOCAL{200};
    [[= config::CB{}]] AtomicField<uint8_t> MAXIMUM_PATHS_EBGP{1};
    [[= config::CB{}]] AtomicField<uint8_t> MAXIMUM_PATHS_IBGP{1};
    OwnedListField<config::BgpNeighborRegistry, types::IPAddress> NEIGHBOR;
    [[= config::CB{}]] ListField<BgpNetwork> NETWORK;
    OwnedListField<config::BgpNeighborRegistry, std::string> PEER_GROUP;
    ValueField<config::PolicyTableMap> TABLE_MAP;
};
}

namespace config
{
/**
 * @brief Per-VRF BGP address-family activation (`address-family ipv4/ipv6 vrf <name>`).
 * @ingroup BGP
 */
struct BgpAfVrfRegistry : public Registry<BgpAfVrfRegistry>
{
    using ContextTypes = Contexts<routing::bgp::BgpProcess>;
    ValueField<std::string> VRF;
    [[= config::CB{}]] OptionalRegistryContainer<config::BgpAddressFamilyRegistry> IPV4_UNICAST;
    [[= config::CB{}]] OptionalRegistryContainer<config::BgpAddressFamilyRegistry> IPV6_UNICAST;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpListenRange
{
    types::IPPrefix prefix{};
    IgnoreCompare<std::string> peerGroup{};
    bool operator==(const BgpListenRange&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] BgpRpkiServer
{
    types::IPAddress address{};
    uint16_t port{};
    uint16_t refreshTime{};
    std::string sshUsername{};
    std::string sshPassword{};
    bool localPort{};
    bool operator==(const BgpRpkiServer&) const = default;
};
}

namespace config
{
/**
 * @brief BGP scope configuration fields.
 * @ingroup BGP
 */
struct BgpRegistry : public Registry<BgpRegistry>
{
    using ContextTypes = Contexts<routing::bgp::BgpProcess>;
    AtomicField<uint32_t> AUTONOMOUS_SYSTEM{0};
    RegistryContainer<config::BgpTransportBaseRegistry> BGP_BASE;
    [[= config::CB{}]] OwnedListField<config::BgpAfVrfRegistry, std::string> AF_VRF;
    [[= config::CB{}]] AtomicField<bool> BGP_ALWAYS_COMPARE_MED{false};
    AtomicField<bool> BGP_AS_DOT_NOTATION{false};
    [[= config::CB{}]] AtomicField<bool> BGP_BEST_PATH_COMPARE_ROUTER_ID{false};
    AtomicField<bool> BGP_BEST_PATH_COST_COMMUNITY_IGNORE{false};
    AtomicField<bool> BGP_BEST_PATH_MED_CONFED{false};
    [[= config::CB{}]] AtomicField<bool> BGP_BEST_PATH_MED_MISSING_AS_WORST{false};
    [[= config::CB{}]] AtomicField<bool> BGP_CLIENT_TO_CLIENT_REFLECTION{false};
    [[= config::CB{}]] OptionalAtomicField<uint32_t> BGP_CLUSTER_ID;
    [[= config::CB{}]] OptionalAtomicField<uint32_t> BGP_CONFEDERATION_IDENTIFIER;
    [[= config::CB{}]] ListField<uint32_t> BGP_CONFEDERATION_PEERS;
    AtomicField<bool> BGP_CONSISTENCY_CHECKER_AUTO_REPAIR{false};
    AtomicField<uint32_t> BGP_CONSISTENCY_CHECKER_AUTO_REPAIR_INTERVAL{1440};
    AtomicField<bool> BGP_CONSISTENCY_CHECKER_ERROR_MESSAGE{false};
    AtomicField<uint32_t> BGP_CONSISTENCY_CHECKER_ERROR_MESSAGE_INTERVAL{1440};
    AtomicField<bool> BGP_DEFAULT_IPV4_UNICAST{true};
    AtomicField<bool> BGP_DEFAULT_IPV6_NEXTHOP{true};
    AtomicField<uint32_t> BGP_DEFAULT_LOCAL_PREFERENCE{100};
    AtomicField<bool> BGP_DEFAULT_ROUTE_TARGET_FILTER{false};
    [[= config::CB{}]] AtomicField<bool> BGP_DETERMINISTIC_MED{false};
    AtomicField<bool> BGP_DMZLINK_BW{false};
    [[= config::CB{}]] AtomicField<bool> BGP_ENFORCE_FIRST_AS{true};
    AtomicField<bool> BGP_ENHANCED_ERROR{false};
    AtomicField<bool> BGP_FAST_EXTERNAL_FAILOVER{true};
    AtomicField<bool> BGP_GRACEFUL_RESTART{false};
    AtomicField<bool> BGP_GRACEFUL_RESTART_EXTENDED{false};
    AtomicField<uint16_t> BGP_GRACEFUL_RESTART_TIME{120};
    AtomicField<uint16_t> BGP_GRACEFUL_RESTART_STALEPATH_TIME{360};
    AtomicField<bool> BGP_LISTEN{false};
    OptionalAtomicField<uint16_t> BGP_LISTEN_LIMIT;
    ListField<BgpListenRange> BGP_LISTEN_RANGE;
    AtomicField<bool> BGP_LOG_NEIGHBOR_CHANGES{false};
    OptionalAtomicField<uint8_t> BGP_MAX_AS_LIMIT;
    OptionalAtomicField<uint16_t> BGP_MAX_COMMUNITY_LIMIT;
    OptionalAtomicField<uint16_t> BGP_MAX_EXT_COMMUNITY_LIMIT;
    OptionalAtomicField<uint16_t> BGP_NOPEERUP_DELAY_COLD_BOOT;
    OptionalAtomicField<uint16_t> BGP_NOPEERUP_DELAY_NSF_SWITCHOVER;
    OptionalAtomicField<uint16_t> BGP_NOPEERUP_DELAY_POST_BOOT;
    OptionalAtomicField<uint16_t> BGP_NOPEERUP_DELAY_USER_INITIATED;
    AtomicField<uint16_t> BGP_REFRESH_MAX_EOR_TIME{60};
    AtomicField<uint16_t> BGP_REFRESH_STALEPATH_TIME{120};
    AtomicField<bool> BGP_REGEX_DETERMINISTIC{true};
    [[= config::CB{}]] OptionalAtomicField<uint32_t> BGP_ROUTER_ID;
    ListField<BgpRpkiServer> BGP_RPKI_SERVER;
    AtomicField<uint8_t> BGP_SCAN_TIME{60};
    [[= config::CB{}]] AtomicField<bool> BGP_SUPPRESS_INACTIVE{false};
    OptionalAtomicField<uint16_t> BGP_UPDATE_DELAY;
    [[= config::CB{}]] OwnedListField<config::BgpNeighborSessionRegistry, types::IPAddress> NEIGHBOR;
    [[= config::CB{}]] OwnedListField<config::BgpNeighborSessionRegistry, std::string> PEER_GROUP;
    ValueField<std::string> ROUTE_SERVER_CONTEXT;
    OwnedListField<config::BgpNeighborRegistry, std::string> TEMPLATE_PEER_POLICY;
    OwnedListField<config::BgpNeighborSessionRegistry, std::string> TEMPLATE_PEER_SESSION;
};
}

#endif // BGP_REGISTRY_H

