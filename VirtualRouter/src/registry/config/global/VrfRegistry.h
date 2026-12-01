/**
 * @file VrfRegistry.h
 * @brief Per-VRF configuration registry: routing, multicast, and static route settings.
 * @ingroup CONFIG_GLOBAL
 */

#ifndef VRF_REGISTRY_H
#define VRF_REGISTRY_H

#include "types/IPAddress.h"
#include "types/Mac.h"

#include "registry/config/ConfigTypes.hpp"
#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/config/Placeholders.hpp"
#include "registry/schema/TupleSchema.hpp"

#include "core/routing/rib/RouteSource.hpp"
#include "interface/configs/InterfaceType.hpp"

namespace core { class VirtualRouter; }

namespace config {
struct OspfRegistry;
struct BgpRegistry;
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfStaticArpEntry
{
    types::IPv4Address address{};
    IgnoreCompare<types::Mac> mac{};
    std::optional<::interface::InterfaceKey> key{};
    bool operator==(const VrfStaticArpEntry&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPIgmpSsmMapStatic
{
    std::string map{};
    types::IPv4Address address{};
    bool operator==(const VrfIPIgmpSsmMapStatic&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPRoute
{
    types::IPv4Prefix destination{};
    ::interface::InterfaceKey outIface{};
    std::optional<types::IPv4Address> forwardAddress{};
    std::optional<std::string> name{};
    std::optional<uint8_t> distance{};
    IgnoreCompare<bool> dhcp{};
    IgnoreCompare<bool> multicast{};
    IgnoreCompare<bool> permanent{};
    std::optional<uint32_t> tag{};
    std::optional<uint16_t> track{};
    bool operator==(const VrfIPRoute&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPRouteStaticBfd
{
    ::interface::InterfaceKey outIface{};
    types::IPv4Address destination{};
    std::optional<std::string> name{};
    std::optional<std::string> multicast{};
    bool operator==(const VrfIPRouteStaticBfd&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPv6Route
{
    types::IPv6Prefix destination{};
    ::interface::InterfaceKey outIface{};
    std::optional<types::IPv6Address> forwardAddress{};
    std::optional<std::string> name{};
    std::optional<uint8_t> distance{};
    IgnoreCompare<bool> multicast{};
    IgnoreCompare<bool> unicast{};
    std::optional<std::string> nexthopVrf{};
    std::optional<uint32_t> tag{};
    bool operator==(const VrfIPv6Route&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPMRoute
{
    types::IPv4Prefix destination{};
    types::IPv4Address nextHop{};
    ::interface::InterfaceKey iface{};
    std::optional<core::RouteSource> source{};
    std::optional<uint32_t> sourceId{};
    std::optional<uint8_t> distance{};
    bool operator==(const VrfIPMRoute&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPv6MldSsmMapStatic
{
    std::string map{};
    types::IPv6Address address{};
    bool operator==(const VrfIPv6MldSsmMapStatic&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] VrfIPv6RouteStaticBfd
{
    ::interface::InterfaceKey iface{};
    types::IPv6Address address{};
    bool multicast{};
    bool operator==(const VrfIPv6RouteStaticBfd&) const = default;
};
}

namespace config
{
struct VrfRegistry : public Registry<VrfRegistry>
{
    using ContextTypes = Contexts<core::VirtualRouter>;
    ListField<VrfStaticArpEntry> ARP_STATIC_ENTRY;
    [[= config::CB{}]] OwnedListField<config::OspfRegistry, uint16_t> ROUTER_OSPF;
    OptionalAtomicField<Incomplete> IP_DOMAIN_LIST;
    OptionalAtomicField<::interface::InterfaceKey> IP_DOMAIN_LOOKUP_SOURCE_INTERFACE;
    OptionalAtomicField<Incomplete> IP_DOMAIN_NAME;
    OptionalAtomicField<Incomplete> IP_HOST;
    ValueField<std::string> IP_IGMP_IMMEDIATE_LEAVE_GROUP_LIST;
    ValueField<uint16_t> IP_IGMP_LIMIT;
    AtomicField<bool> IP_IGMP_SSM_MAP{false};
    AtomicField<bool> IP_IGMP_SSM_MAP_QUERY_DNS{false};
    ValueField<VrfIPIgmpSsmMapStatic> IP_IGMP_SSM_MAP_STATIC;
    ListField<VrfIPMRoute> IP_MROUTE;
    OptionalAtomicField<Incomplete> IP_MSDP;
    OptionalAtomicField<Incomplete> IP_MULTICAST;
    AtomicField<bool> IP_MULTICAST_ROUTING{false};
    OptionalAtomicField<types::IPAddress> IP_NAME_SERVER;
    OptionalAtomicField<Incomplete> IP_PIM;
    OptionalAtomicField<::interface::InterfaceKey> IP_RADIUS_SOURCE_INTERFACE;
    ListField<VrfIPRoute> IP_ROUTE;
    AtomicField<bool> IP_ROUTE_PROFILE{false};
    AtomicField<uint8_t> IP_ROUTE_STATIC_ADJUST_TIME{60};
    ListField<VrfIPRouteStaticBfd> IP_ROUTE_STATIC_BFD;
    AtomicField<bool> IP_ROUTE_STATIC_INTER_VRF{true};
    AtomicField<bool> IPV6_MLD_SSM_MAP{false};
    AtomicField<bool> IPV6_MLD_SSM_MAP_QUERY_DNS{false};
    ListField<VrfIPv6MldSsmMapStatic> IPV6_MLD_SSM_MAP_STATIC;
    OptionalAtomicField<uint16_t> IPV6_MLD_STATE_LIMIT;
    OptionalAtomicField<Incomplete> IPV6_MULTICAST;
    AtomicField<bool> IPV6_MULTICAST_ROUTING{false};
    OptionalAtomicField<Incomplete> IPV6_PIM;
    ListField<VrfIPv6Route> IPV6_ROUTE;
    ListField<VrfIPv6RouteStaticBfd> IPV6_ROUTE_STATIC_BFD;
    AtomicField<bool> IPV6_ROUTE_STATIC_RESOLVE{false};
};
}

#endif // VRF_REGISTRY_H
