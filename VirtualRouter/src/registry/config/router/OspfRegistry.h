/**
 * @file OspfRegistry.h
 * @brief OSPF configuration registry: process, area, virtual-link, and OSPFv3 AF settings.
 * @ingroup OSPF
 */

#ifndef OSPF_REGISTRY_H
#define OSPF_REGISTRY_H

#include <string>

#include "registry/schema/EnumSchema.hpp"
#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "registry/config/policy/PolicyTypes.hpp"

#include "types/IPAddress.h"
#include "registry/config/router/OspfInterfaceRegistry.h"

namespace routing::ospf { class OspfProcess; struct Ospfv3Instance; class Area; }
namespace config { struct OspfRegistry; }

namespace config
{
enum class OspfAreaType { NORMAL, STUB, NSSA };
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfAreaRange
{
    types::IPPrefix prefix{};
    bool notAdvertise{};
    std::optional<uint32_t> cost{};
    bool operator==(const OspfAreaRange&) const = default;
};
}


namespace config
{
/**
 * @brief Per-area OSPF configuration fields (type, authentication, stub cost, NSSA).
 * @ingroup OSPF
 */
struct OspfAreaRegistry : public Registry<OspfAreaRegistry>
{
    using ContextTypes = Contexts<routing::ospf::Area>;
    ValueField<config::OspfIPsec> IPSEC;
    AtomicField<config::OspfAuthType> AUTHENTICATION_TYPE{config::OspfAuthType::NULL_AUTH};
    OptionalAtomicField<uint32_t> DEFAULT_COST;
    ValueField<std::string> FILTER_LIST_IN;
    ValueField<std::string> FILTER_LIST_OUT;
    [[= config::CB{}]] AtomicField<config::OspfAreaType> AREA_TYPE{config::OspfAreaType::NORMAL};
    AtomicField<bool> NSSA_DEFAULT_ORIGINATE{false};
    AtomicField<uint32_t> NSSA_DEFAULT_METRIC{1};
    AtomicField<uint8_t> NSSA_DEFAULT_METRIC_TYPE{2};
    AtomicField<bool> NSSA_DEFAULT_ONLY{false};
    AtomicField<bool> NSSA_NO_REDISTRIBUTION{false};
    AtomicField<bool> NSSA_ALWAYS_TRANSLATE{false};
    AtomicField<bool> NSSA_SUPPRESS_FA{false};
    AtomicField<bool> NO_EXT{false};
    AtomicField<bool> NO_SUMMARY{false};
    AtomicField<bool> NO_TRANSIT{false};
    [[= config::CB{}]] ListField<OspfAreaRange> RANGE;
    OwnedListField<config::OspfVirtualLinkRegistry, uint32_t> VIRTUAL_LINKS;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfTrafEngInterface
{
    uint32_t interfaceId{};
    uint32_t area{};
    bool operator==(const OspfTrafEngInterface&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfTrafEngMeshGroup
{
    uint32_t groupId{};
    uint32_t interfaceId{};
    uint32_t area{};
    bool operator==(const OspfTrafEngMeshGroup&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfNetwork
{
    types::IPPrefix prefix{};
    uint32_t area{};
    bool operator==(const OspfNetwork&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfSummaryAddress
{
    types::IPPrefix prefix{};
    bool notAdvertise{};
    bool nssaOnly{};
    std::optional<uint32_t> tag{};
    bool operator==(const OspfSummaryAddress&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfQueueDepth
{
    bool unlimited{};
    uint32_t depth{};
    bool operator==(const OspfQueueDepth&) const = default;
};
}


namespace config
{
/**
 * @brief OSPF process-level configuration fields (areas, timers, redistribution, SPF tuning).
 * @ingroup OSPF
 */
struct OspfRegistry : public Registry<OspfRegistry>
{
    using ContextTypes = Contexts<routing::ospf::OspfProcess, routing::ospf::Ospfv3Instance>;

    OptionalAtomicField<uint16_t> PROCESS_ID;
    [[= config::CB{}]] [[= config::VB{}]] OwnedListField<config::OspfRegistry, std::string> IPV4_INSTANCES;
    [[= config::CB{}]] [[= config::VB{}]] OwnedListField<config::OspfRegistry, std::string> IPV6_INSTANCES;
    OwnedListField<config::OspfAreaRegistry, uint32_t> AREA_CONFIGS;
    AtomicField<uint32_t> REFERENCE_BANDWIDTH{100};
    AtomicField<bool> BFD{false};
    AtomicField<bool> LLS{true};
    AtomicField<bool> OPAQUE{false};
    AtomicField<bool> NORMAL{true};
    AtomicField<bool> TRANSIT{false};
    AtomicField<bool> NO_TRANSIT{false};
    AtomicField<bool> DEFAULT_ORIGINATE_ALWAYS{false};
    AtomicField<uint32_t> DEFAULT_ORIGINATE_METRIC{1};
    AtomicField<uint8_t> DEFAULT_ORIGINATE_METRIC_TYPE{2};
    ListField<std::string> DEFAULT_ORIGINATE_ROUTE_MAP;
    OptionalAtomicField<uint32_t> DEFAULT_METRIC;
    AtomicField<bool> DISCARD_INTERNAL{true};
    AtomicField<uint8_t> DISCARD_INTERNAL_DISTANCE{110};
    AtomicField<bool> DISCARD_EXTERNAL{true};
    AtomicField<uint8_t> DISCARD_EXTERNAL_DISTANCE{110};
    AtomicField<uint8_t> EXTERNAL_DISTANCE{110};
    AtomicField<uint8_t> INTER_AREA_DISTANCE{110};
    AtomicField<uint8_t> INTRA_AREA_DISTANCE{110};
    ValueField<config::PolicyDistributeList> DISTRIBUTE_LIST_IN;
    ValueField<config::PolicyDistributeList> DISTRIBUTE_LIST_OUT;
    AtomicField<bool> EVENT_LOG_ONE_SHOT{false};
    AtomicField<bool> EVENT_LOG_PAUSE{false};
    AtomicField<uint64_t> EVENT_LOG_SIZE{0};
    AtomicField<bool> GRACEFUL_HELPER{false};
    AtomicField<bool> GRACEFUL_STRICT_CHECKING{false};
    AtomicField<bool> IGNORE_MOSPF{true};
    AtomicField<bool> SNMP_IFINDEX{false};
    OptionalAtomicField<uint8_t> RETRANSMISSION_DC_LIMIT;
    OptionalAtomicField<uint8_t> RETRANSMISSION_NON_DC_LIMIT;
    AtomicField<bool> RETRANSMISSION_DC_LIMIT_DISABLED{false};
    AtomicField<bool> RETRANSMISSION_NON_DC_LIMIT_DISABLED{false};
    AtomicField<bool> LOG_ADJACENCY_CHANGES{false};
    AtomicField<bool> LOG_ADJACENCY_DETAILS{false};
    AtomicField<bool> LRC_FORWARDING_ADDRESS{true};
    AtomicField<bool> LRC_INTER_AREA_SUMMARY{true};
    AtomicField<bool> LRC_NSSA_TRANSLATION{false};
    AtomicField<bool> MAX_METRIC_EXTERNAL{false};
    AtomicField<uint32_t> MAX_METRIC_EXTERNAL_OVERRIDE{16711680};
    AtomicField<bool> MAX_METRIC_INCLUDE_STUB{false};
    OptionalAtomicField<uint16_t> MAX_METRIC_ON_STARTUP_TIME;
    AtomicField<bool> MAX_METRIC_ON_STARTUP_WAIT_FOR_BGP{false};
    AtomicField<bool> MAX_METRIC_SUMMARY_LSA{false};
    OptionalAtomicField<uint32_t> MAX_LSA;
    AtomicField<uint8_t> MAX_LSA_THRESHOLD{75};
    OptionalAtomicField<uint16_t> MAX_LSA_IGNORE_COUNT;
    AtomicField<uint16_t> MAX_LSA_IGNORE_TIME{5};
    OptionalAtomicField<uint16_t> MAX_LSA_RESET_TIME;
    AtomicField<bool> MAX_LSA_WARNING_ONLY{false};
    AtomicField<uint8_t> MAXIMUM_PATHS{4};
    ListField<uint32_t> MPLS_LDP_AREAS;
    ListField<uint32_t> MPLS_TRAF_ENG_AREAS;
    ListField<OspfTrafEngInterface> MPLS_TRAF_ENG_INTERFACES;
    ListField<OspfTrafEngMeshGroup> MPLS_TRAF_ENG_MESH_GROUP;
    AtomicField<bool> MPLS_TRAF_ENG_MULTICAST_INACT{false};
    OptionalAtomicField<uint32_t> MPLS_TRAF_ENG_ROUTER_ID;
    [[= config::CB{}]] ListField<OspfNetwork> NETWORKS;
    [[= config::CB{}]] ListField<config::OspfNeighbor> NEIGHBORS;
    [[= config::CB{}]] ListField<::interface::InterfaceKey> PASSIVE_INTERFACES;
    ListField<std::string> PREFIX_PRIORITY_ROUTE_MAP;
    AtomicField<bool> PREFIX_SUPPRESSION{false};
    ValueField<OspfQueueDepth> HELLO_QUEUE_DEPTH;
    ValueField<OspfQueueDepth> UPDATE_QUEUE_DEPTH;
    OptionalAtomicField<uint32_t> ROUTER_ID;
    AtomicField<bool> SHUTDOWN{false};
    OptionalAtomicField<std::nullptr_t> REDISTRIBUTE;
    OptionalAtomicField<std::nullptr_t> SNMP;
    [[= config::CB{}]] ListField<OspfSummaryAddress> SUMMARY_ADDRESS;
    AtomicField<uint32_t> LSA_ARRIVAL{1000};
    AtomicField<uint8_t> FLOOD_PACING{33};
    AtomicField<uint16_t> LSA_GROUP_PACING{240};
    AtomicField<uint8_t> RETRANSMISSION_PACING{66};
    AtomicField<uint32_t> LSA_THROTTLE_DELAY{0};
    AtomicField<uint32_t> LSA_THROTTLE_HOLD{5000};
    AtomicField<uint32_t> LSA_THROTTLE_MAX{5000};
    AtomicField<uint32_t> SPF_THROTTLE_DELAY{5000};
    AtomicField<uint32_t> SPF_THROTTLE_HOLD{10000};
    AtomicField<uint32_t> SPF_THROTTLE_MAX{10000};
    ListField<config::PolicyTableMap> TABLE_MAP;
    AtomicField<bool> TRAFFIC_SHARE_MIN{false};
    AtomicField<bool> TTL_SEC{false};
    AtomicField<uint8_t> TTL_SEC_HOPS{1};
};
}

#endif // OSPF_REGISTRY_H
