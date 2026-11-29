/**
 * @file RouteMapRegistry.h
 * @brief Route-map configuration schema: match conditions, set actions, and sequence ordering.
 * @ingroup CONFIG_POLICY
 */

#ifndef ROUTE_MAP_REGISTRY_H
#define ROUTE_MAP_REGISTRY_H

#include "types/IPAddress.h"

#include "core/routing/rib/RouteSource.hpp"
#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "interface/configs/InterfaceType.hpp"

#undef IPV6_NEXTHOP

namespace config
{
namespace policy
{
/**
 * @brief IS-IS / OSPF redistribution level for the `set level` route-map action.
 * @ingroup CONFIG_POLICY
 */
enum class Level
{
    LEVEL_1,   ///< Redistribute into IS-IS Level-1 or OSPF Level-1 only.
    LEVEL_2,   ///< Redistribute into IS-IS Level-2 or OSPF Level-2 only.
    LEVEL_1_2, ///< Redistribute into both levels.
    NSSA_ONLY  ///< Redistribute into OSPF NSSA areas only.
};

/**
 * @brief Route metric type for the `set metric-type` route-map action.
 * @ingroup CONFIG_POLICY
 */
enum class MetricType
{
    EXTERNAL, ///< EIGRP external metric.
    INTERNAL, ///< EIGRP internal metric.
    TYPE_1,   ///< OSPF external Type 1 (cost accumulates through AS).
    TYPE_2    ///< OSPF external Type 2 (cost does not accumulate).
};

/**
 * @brief BGP ORIGIN attribute value for the `set origin` route-map action.
 * @ingroup CONFIG_POLICY
 */
enum class Origin
{
    IGP,       ///< Route originated via IGP (well-known, mandatory).
    INCOMPLETE ///< Origin unknown — typically redistributed from another protocol.
};

/**
 * @brief Extended community cost attribute selector for `set extcommunity cost`.
 * @ingroup CONFIG_POLICY
 */
enum class ExtCommunityAttr
{
    IGP,           ///< Apply cost to the IGP metric field.
    PRE_BESTPATH   ///< Apply cost before the best-path selection process.
};

/**
 * @brief Arithmetic operation for the `set metric` route-map action.
 * @ingroup CONFIG_POLICY
 */
enum class MetricOperation
{
    NONE, ///< Set metric to an absolute value.
    ADD,  ///< Add to the existing metric.
    SUB   ///< Subtract from the existing metric.
};
}
}

namespace config
{
/**
 * @brief Fields for the `set ip next-hop` / `set ipv6 next-hop` base block shared between
 *        `set base` and `set default` route-map actions.
 * @ingroup CONFIG_POLICY
 */
struct RouteMapSequenceBaseRegistry : public Registry<RouteMapSequenceBaseRegistry>
{
    ListField<::interface::InterfaceKey> INTERFACE;
    ListField<types::IPv4Address> IP_GLOBAL_NEXTHOP;
    ListField<types::IPv4Address> IP_NEXTHOP;
    ValueField<std::string> IP_VRF;
    ListField<types::IPv6Address> IPV6_GLOBAL_NEXTHOP;
    ListField<types::IPv6Address> IPV6_NEXTHOP;
    ValueField<std::string> IPV6_VRF;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] PolicyRouteMapApathsAdvertise
{
    bool all{};
    bool best{};
    std::optional<std::tuple<uint8_t, uint8_t>> bestRange{};
    bool operator==(const PolicyRouteMapApathsAdvertise&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] PolicyRouteMapMetricRange
{
    uint32_t metric{};
    uint32_t deviation{};
    bool operator==(const PolicyRouteMapMetricRange&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] PolicyRouteMapSourceProtocol
{
    core::RouteSource source{};
    uint32_t protocol{};
    bool operator==(const PolicyRouteMapSourceProtocol&) const = default;
};
}


namespace config
{
struct RouteMapSequenceRegistry : public Registry<RouteMapSequenceRegistry>
{
    AtomicField<bool> PERMIT{true};
    ValueField<std::string> DESCRIPTION;
    OptionalAtomicField<uint16_t> CONTINUE;
    ValueField<PolicyRouteMapApathsAdvertise> MATCH_APATHS_ADVERTISE_SET;
    ListField<uint16_t> MATCH_AS_PATH;
    ListField<std::string> MATCH_COMMUNITY;
    ListField<std::string> MATCH_EXTCOMMUNITY;
    ListField<::interface::InterfaceKey> MATCH_INTERFACE;
    ListField<std::string> MATCH_IP_ADDRESS_ACL;
    ListField<std::string> MATCH_IP_ADDRESS_PREFIX_LIST;
    ListField<std::string> MATCH_IP_NEXT_HOP_ACL;
    ListField<std::string> MATCH_IP_NEXT_HOP_PREFIX_LIST;
    ListField<std::string> MATCH_IP_REDISTRIBUTION_SOURCE_ACL;
    ListField<std::string> MATCH_IP_REDISTRIBUTION_SOURCE_PREFIX_LIST;
    ListField<std::string> MATCH_IP_ROUTE_SOURCE_ACL;
    ListField<std::string> MATCH_IP_ROUTE_SOURCE_PREFIX_LIST;
    ListField<std::string> MATCH_IP_ROUTE_REDISTRIBUTION_SOURCE_ACL;
    ListField<std::string> MATCH_IP_ROUTE_REDISTRIBUTION_SOURCE_PREFIX_LIST;
    ListField<std::string> MATCH_IPV6_ADDRESS_ACL;
    ListField<std::string> MATCH_IPV6_ADDRESS_PREFIX_LIST;
    ListField<std::string> MATCH_IPV6_NEXT_HOP_ACL;
    ListField<std::string> MATCH_IPV6_NEXT_HOP_PREFIX_LIST;
    ListField<std::string> MATCH_IPV6_ROUTE_SOURCE_ACL;
    ListField<std::string> MATCH_IPV6_ROUTE_SOURCE_PREFIX_LIST;
    OptionalAtomicField<uint32_t> MATCH_MIN_PACKET_LENGTH;
    OptionalAtomicField<uint32_t> MATCH_MAX_PACKET_LENGTH;
    ListField<uint32_t> MATCH_LOCAL_PREFERENCE;
    ListField<std::string> MATCH_MDT_GROUP;
    ListField<PolicyRouteMapMetricRange> MATCH_METRIC;
    ListField<PolicyRouteMapMetricRange> MATCH_EXTERNAL_METRIC;
    AtomicField<bool> MATCH_MPLS_LABEL{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_EXTERNAL_TYPE_1{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_EXTERNAL_TYPE_2{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_INTERNAL{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_LEVEL_1{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_LEVEL_2{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_LOCAL{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_NSSA_TYPE_1{false};
    AtomicField<bool> MATCH_ROUTE_TYPE_NSSA_TYPE_2{false};
    AtomicField<bool> MATCH_RKPI_INVALID{false};
    AtomicField<bool> MATCH_RKPI_NOT_FOUND{false};
    AtomicField<bool> MATCH_RKPI_VALID{false};
    ListField<PolicyRouteMapSourceProtocol> MATCH_SOURCE_PROTOCOL;
    ListField<uint32_t> MATCH_TAG;
    ListField<std::string> MATCH_TAG_LIST;
    ListField<uint32_t> SET_AS_PATH_PREPEND;
    OptionalAtomicField<uint8_t> SET_AS_PATH_PREPEND_LAST_AS;
    AtomicField<bool> SET_AS_PATH_TAG{false};
    AtomicField<bool> SET_AUTOMATIC_TAG{false};
    ValueField<std::string> SET_COMM_LIST_DEL;
    ListField<uint32_t> SET_COMMUNITY;
    OptionalAtomicField<uint32_t> SET_EXTCOM_LIST_DEL;
    OptionalAtomicField<uint32_t> SET_EXTCOMMUNITY_COST;
    OptionalAtomicField<uint8_t> SET_EXTCOMMUNITY_COST_ID;
    OptionalAtomicField<config::policy::ExtCommunityAttr> SET_EXTCOMMUNITY_COST_ATTR;
    ListField<uint64_t> SET_EXTCOMMUNITY_RT;
    AtomicField<bool> SET_EXTCOMMUNITY_RT_ADDITIVE{false};
    OptionalAtomicField<uint64_t> SET_EXTCOMMUNITY_SOO;
    AtomicField<bool> SET_GLOBAL{false};
    ValueField<std::string> SET_IP_ADDRESS_PREFIX_LIST;
    OptionalAtomicField<uint8_t> SET_IP_DF;
    OptionalAtomicField<uint8_t> SET_IP_PRECEDENCE;
    OptionalAtomicField<uint8_t> SET_IP_QOS_GROUP;
    OptionalAtomicField<uint8_t> SET_IP_TOS;
    ValueField<std::string> SET_IPV6_ADDRESS_PREFIX_LIST;
    OptionalAtomicField<uint8_t> SET_IPV6_PRECEDENCE;
    OptionalAtomicField<config::policy::Level> SET_LEVEL;
    OptionalAtomicField<uint32_t> SET_LOCAL_PREFERENCE;
    OptionalAtomicField<uint32_t> SET_METRIC;
    AtomicField<config::policy::MetricOperation> SET_METRIC_OPERATION{config::policy::MetricOperation::NONE};
    OptionalAtomicField<config::policy::MetricType> SET_METRIC_TYPE;
    AtomicField<bool> SET_MPLS_LABEL{false};
    OptionalAtomicField<config::policy::Origin> SET_ORIGIN;
    OptionalAtomicField<uint32_t> SET_TAG;
    OptionalAtomicField<uint8_t> SET_TRAFFIC_INDEX;
    ValueField<std::string> SET_VRF;
    OptionalAtomicField<uint16_t> SET_WEIGHT;
    RegistryContainer<config::RouteMapSequenceBaseRegistry> SET_BASE;
    RegistryContainer<config::RouteMapSequenceBaseRegistry> SET_DEFAULT;
};
}

namespace config
{
/**
 * @brief Top-level fields for a named route-map (ordered sequence of RouteMapSequenceRegistry entries).
 * @ingroup CONFIG_POLICY
 */
struct RouteMapRegistry : public Registry<RouteMapRegistry>
{
    OwnedListField<config::RouteMapSequenceRegistry, uint16_t> SEQUENCES;
};
}

#endif // ROUTE_MAP_REGISTRY_H
