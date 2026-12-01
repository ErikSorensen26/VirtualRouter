/**
 * @file EigrpRegistry.h
 * @brief EIGRP configuration registry: process, AF, and interface settings.
 * @ingroup EIGRP
 */

#ifndef EIGRP_REGISTRY_H
#define EIGRP_REGISTRY_H

#include <string>
#include "types/IPAddress.h"
#include "types/EnumBitMap.hpp"

#include "registry/config/ConfigTypes.hpp"
#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "registry/config/policy/PolicyTypes.hpp"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/router/EigrpInterfaceRegistry.h"

namespace routing::eigrp { class Eigrp; struct EigrpNeighborContext; } ///< EIGRP objects bound via these registries' Context.
namespace core { class Global; }

namespace config
{
/**
 * @brief Traffic sharing strategy across equal-cost EIGRP paths.
 * @ingroup EIGRP
 */
enum class EigrpTrafficShareMode { BALENCED, MINIMUM };
}

namespace config
{
/**
 * @brief EIGRP stub router advertisement flags.
 * @ingroup EIGRP
 */
enum class EigrpStub { CONNECTED, RECEIVE_ONLY, REDISTRIBUTED, STATIC, SUMMARY };
}

namespace config
{
struct [[= schema::TupleSchema{}]] EigrpOffsetList
{
    std::string list{};
    uint32_t offset{};
    ::interface::InterfaceKey interface{};
    bool operator==(const EigrpOffsetList&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] EigrpDefaultMetrics
{
    uint32_t bandwidth{};
    uint32_t delay{};
    uint8_t reliability{};
    uint8_t load{};
    uint16_t mtu{};
    bool operator==(const EigrpDefaultMetrics&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] EigrpAdminDistanceRange
{
    uint8_t distance{};
    types::IPAddress address{};
    types::IPAddress wildcard{};
    std::string accessList{};
    bool operator==(const EigrpAdminDistanceRange&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] EigrpSummaryMetric
{
    types::IPPrefix prefix{};
    IgnoreCompare<uint32_t> bandwidth{};
    IgnoreCompare<uint32_t> delay{};
    IgnoreCompare<uint8_t> reliability{};
    IgnoreCompare<uint8_t> load{};
    IgnoreCompare<uint16_t> mtu{};
    IgnoreCompare<uint8_t> distance{};
    bool operator==(const EigrpSummaryMetric&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] EigrpWeight
{
    uint8_t w1{};
    uint8_t w2{};
    uint8_t w3{};
    uint8_t w4{};
    uint8_t w5{};
    uint8_t w6{};
    bool operator==(const EigrpWeight&) const = default;
};
}

namespace config
{
/**
 * @brief Static-neighbor EIGRP configuration fields (used for non-multicast-capable links).
 * @ingroup EIGRP
 */
struct EigrpNeighborRegistry : public Registry<EigrpNeighborRegistry>
{
    using ContextTypes = Contexts<routing::eigrp::EigrpNeighborContext>;
    [[= config::CB{}]] OptionalAtomicField<::interface::InterfaceKey> INTERFACE;
    AtomicField<uint32_t> MAXIMUM_PREFIX{0};
    AtomicField<uint8_t> MAXIMUM_PREFIX_THRESHOLD{75};
    AtomicField<bool> MAXIMUM_PREFIX_WARNINGS{false};
    ValueField<std::string> DESCRIPTION;
};
}

namespace config
{
/**
 * @brief EIGRP process-level configuration fields.
 * @ingroup EIGRP
 */
struct EigrpRegistry : public Registry<EigrpRegistry>
{
    using ContextTypes = Contexts<routing::eigrp::Eigrp>;
    [[=CB{}]] AtomicField<bool> AUTO_SUMMARIZATION{false};
    [[=CB{}]] OwnedListField<config::EigrpInterfaceRegistry, ::interface::InterfaceKey> AF_INTERFACE;
    RegistryContainer<config::EigrpInterfaceRegistry> AF_INTERFACE_DEFAULT;
    AtomicField<bool> BFD_ALL_INTERFACE{false};
    OptionalAtomicField<::interface::InterfaceKey> BFD_INTERFACE;
    ValueField<std::string> DEFAULT_INFORMATION_IN;
    ValueField<std::string> DEFAULT_INFORMATION_OUT;
    ValueField<EigrpDefaultMetrics> DEFAULT_METRICS;
    ListField<EigrpAdminDistanceRange> ADMIN_DISTANCE_RANGES;
    AtomicField<uint8_t> INTERNAL_ADMIN_DISTANCE{90};
    AtomicField<uint8_t> EXTERNAL_ADMIN_DISTANCE{170};
    ListField<config::PolicyDistributeList> DISTRIBUTE_LIST_IN;
    ListField<config::PolicyDistributeList> DISTRIBUTE_LIST_OUT;
    AtomicField<uint32_t> MAX_EVENT_LOG_SIZE{500};
    OptionalAtomicField<uint32_t> DEFAULT_ROUTE_TAG;
    AtomicField<bool> LOG_NEIGHBOR_CHANGES{true};
    AtomicField<bool> LOG_NEIGHBOR_WARNINGS{false};
    AtomicField<uint16_t> LOG_NEIGHBOR_WARNINGS_INTERVAL{10};
    [[=CB{}]] OptionalAtomicField<uint32_t> ROUTER_ID;
    OptionalAtomicField<types::EnumBitMap<config::EigrpStub>> STUB;
    ValueField<std::string> STUB_LEAK_MAP;
    OptionalAtomicField<uint64_t> STUB_SITE;
    AtomicField<bool> FAST_REROUTE_LOAD_SHARING{false};
    AtomicField<bool> FAST_REROUTE_PER_PREFIX_ALL{false};
    ValueField<std::string> FAST_REROUTE_PER_PREFIX_ROUTE_MAP;
    OptionalAtomicField<uint8_t> FAST_REROUTE_TIE_BREAK_INTERFACE_DISJOINT;
    OptionalAtomicField<uint8_t> FAST_REROUTE_TIE_BREAK_LINECARD_DISJOINT;
    OptionalAtomicField<uint8_t> FAST_REROUTE_TIE_BREAK_LOWEST_BACKUP_PATH_METRIC;
    OptionalAtomicField<uint8_t> FAST_REROUTE_TIE_BREAK_SRLG_DISJOINT;
    AtomicField<uint8_t> MAX_PATHS{4};
    AtomicField<uint8_t> MAX_HOPS{100};
    [[=CB{}]] ValueField<EigrpWeight> WEIGHTS;
    [[=CB{}]] OwnedListField<config::EigrpNeighborRegistry, types::IPAddress> NEIGHBOR;
    ValueField<EigrpOffsetList> OFFSET_LIST_IN;
    ValueField<EigrpOffsetList> OFFSET_LIST_OUT;
    [[=CB{}]] ListField<::interface::InterfaceKey> PASSIVE_INTERFACES;
    [[=CB{}]] AtomicField<bool> SHUTDOWN{false};
    ListField<EigrpSummaryMetric> SUMMARY_METRIC;
    OptionalAtomicField<uint16_t> ACTIVE_TIME;
    AtomicField<bool> ACTIVE_DISABLED{false};
    AtomicField<uint16_t> GRACEFUL_PURGE_TIME{240};
    AtomicField<bool> NON_STOP_FORWARDING{false};
    AtomicField<uint32_t> WIDE_METRIC{10000000};
    AtomicField<uint8_t> RIB_SCALE{128};
    AtomicField<uint32_t> MAXIMUM_PREFIX{0};
    AtomicField<bool> MAXIMUM_PREFIX_DAMPENING{false};
    AtomicField<uint8_t> MAXIMUM_PREFIX_THRESHOLD{75};
    AtomicField<bool> MAXIMUM_PREFIX_WARNINGS{false};
    AtomicField<uint16_t> MAXIMUM_PREFIX_RESET_TIME{0};
    AtomicField<uint16_t> MAXIMUM_PREFIX_RESTART{0};
    AtomicField<uint16_t> MAXIMUM_PREFIX_RESTART_COUNT{1};
    AtomicField<uint32_t> NEIGHBOR_MAXIMUM_PREFIX{0};
    AtomicField<bool> NEIGHBOR_MAXIMUM_PREFIX_DAMPENING{false};
    AtomicField<bool> NEIGHBOR_MAXIMUM_PREFIX_WARNINGS{false};
    AtomicField<uint8_t> NEIGHBOR_MAXIMUM_PREFIX_THRESHOLD{75};
    AtomicField<uint16_t> NEIGHBOR_MAXIMUM_PREFIX_RESET_TIME{0};
    AtomicField<uint16_t> NEIGHBOR_MAXIMUM_PREFIX_RESTART{0};
    AtomicField<uint16_t> NEIGHBOR_MAXIMUM_PREFIX_RESTART_COUNT{1};
    AtomicField<bool> SOFT_SIA{false};
    AtomicField<config::EigrpTrafficShareMode> TRAFFIC_SHARE{config::EigrpTrafficShareMode::BALENCED};
    [[=CB{}]] AtomicField<uint8_t> VARIANCE{1};
};
}


namespace config
{
/**
 * @brief Named-mode EIGRP container fields (IPv4 and IPv6 AF instances, shutdown).
 * @ingroup EIGRP
 */
struct EigrpNamedRegistry : public Registry<EigrpNamedRegistry>
{
    using ContextTypes = Contexts<core::Global>;
    OptionalAtomicField<uint16_t> AS;
    [[=CB{}]] [[=VB{}]] OwnedListField<config::EigrpRegistry, std::string> V4_INSTANCES;
    [[=CB{}]] [[=VB{}]] OwnedListField<config::EigrpRegistry, std::string> V6_INSTANCES;
    AtomicField<bool> SHUTDOWN{false};
};
}

#endif // EIGRP_REGISTRY_H
