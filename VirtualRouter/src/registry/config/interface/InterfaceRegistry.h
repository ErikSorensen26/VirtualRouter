/**
 * @file InterfaceRegistry.h
 * @brief Per-interface configuration schema: IP addressing, BFD, QoS, OSPF, EIGRP, and NDP.
 * @ingroup CONFIG_INTERFACE
 */

/**
 * @defgroup CONFIG_INTERFACE Interface Configuration
 * @ingroup CONFIG
 * @brief Configuration schemas for network interface parameters.
 */

#ifndef INTERFACE_REGISTRY_H
#define INTERFACE_REGISTRY_H

#include <IPAddress.h>
#include <Mac.h>

#include "registry/config/ConfigTypes.hpp"
#include "registry/config/ConfigBuilder.hpp"
#include "registry/TupleSchema.hpp"
#include "registry/config/router/OspfInterfaceRegistry.h"
#include "interface/configs/InterfaceType.hpp"

#include "ArpRegistry.h"
#include "NdpRegistry.h"

#undef IP_MTU
#undef IPV6_MTU

struct IncompleteIf {};

namespace interface { struct InterfaceKey; class Interface; }

namespace config
{
struct [[= config::TupleSchema{}]] InterfaceSecondaryAddress
{
    types::IPv4Prefix prefix{};
    std::string vrf{};
    bool operator==(const InterfaceSecondaryAddress&) const = default;
};
}

namespace config
{
struct [[= config::TupleSchema{}]] InterfaceHelperAddress
{
    types::IPv4Address address{};
    bool global{};
    std::string vrf{};
    bool operator==(const InterfaceHelperAddress&) const = default;
};
}

namespace config
{
struct [[= config::TupleSchema{}]] InterfaceIPv6Address
{
    types::IPv6Address address{};
    std::string prefixName{};
    IGNOR(bool) eui64{};
    IGNOR(bool) anycast{};
    bool operator==(const InterfaceIPv6Address&) const = default;
};
}


namespace config
{
struct InterfaceRegistry : public Registry<InterfaceRegistry>
{
    using ContextType = interface::Interface;
    ValueField<std::string> AAA_CONNECTION_INFO;
    RegistryContainer<ArpRegistry> ARP;
    AtomicField<uint32_t> BANDWIDTH{100000};
    AtomicField<uint32_t> BANDWIDTH_RECEIVE{0};
    OptionalAtomicField<uint32_t> BANDWIDTH_INHERITANCE;
    OptionalAtomicField<uint32_t> BANDWIDTH_RECEIVE_INHERITANCE;
    AtomicField<bool> BFD_ECHO{true};
    AtomicField<uint16_t> BFD_INTERVAL{250};
    AtomicField<uint16_t> BFD_INTERVAL_MIN_RX{250};
    AtomicField<uint8_t> BFD_INTERVAL_MULTIPLIER{3};
    ValueField<std::string> BFD_TEMPLATE;
    AtomicField<bool> CDP{true};
    OptionalAtomicField<uint8_t> CHANNEL_GROUP;
    OptionalAtomicField<IncompleteIf> CRYPTO;
    AtomicField<uint8_t> DAMPENING_HALF_LIFE{5};
    AtomicField<uint16_t> DAMPENING_REUSE{1000};
    AtomicField<uint16_t> DAMPENING_THRESHOLD{2000};
    AtomicField<uint8_t> DAMPENING_MAX_DURATION{20};
    AtomicField<uint16_t> DAMPENING_RESTART_PENALTY{1000};
    AtomicField<uint32_t> DELAY{0};
    ValueField<std::string> DESCRIPTION;
    AtomicField<uint16_t> DOT1Q_TUNNELING_ETHERNET{0x8100};
    OptionalAtomicField<IncompleteIf> FLOW_SAMPLER;
    OptionalAtomicField<IncompleteIf> GLBP;
    OptionalAtomicField<IncompleteIf> HISTORY_BPS;
    OptionalAtomicField<IncompleteIf> HISTORY_PPS;
    AtomicField<uint32_t> HOLD_QUEUE_LENGTH{40};
    AtomicField<uint32_t> HOLD_QUEUE_IN{75};
    OptionalAtomicField<IncompleteIf> IP_ACCESS_GROUP;
    [[= config::CB{}]] OptionalAtomicField<types::IPv4Prefix> IP_ADDRESS;
    [[= config::CB{}]] ListField<InterfaceSecondaryAddress> IP_ADDRESS_SECONDARY;
    [[= config::CB{}]] AtomicField<bool> IP_ADDRESS_DHCP{false};
    AtomicField<bool> IP_BFD_FAST_EXTERNAL_FALLOVER{false};
    AtomicField<bool> IP_CEF_ACCOUNTING_NON_RECURSIVE{false};
    OptionalAtomicField<IncompleteIf> IP_DHCP;
    OptionalAtomicField<IncompleteIf> IP_DIRECT_BROADCAST;
    AtomicField<bool> IP_FLOW_INGRESS{false};
    AtomicField<bool> IP_FLOW_EGRESS{false};
    OptionalAtomicField<IncompleteIf> IP_FLOW_MONITOR;
    ListField<InterfaceHelperAddress> IP_HELPER_ADDRESS;
    OptionalAtomicField<IncompleteIf> IP_IGMP;
    OptionalAtomicField<::interface::InterfaceKey> IP_LISP_SOURCE_LOCATOR;
    AtomicField<bool> IP_LOAD_SHARING_PER_DESTINATION{true};
    AtomicField<bool> IP_LOAD_SHARING_PER_PACKET{false};
    AtomicField<bool> IP_LOCAL_PROXY_ARP{false};
    AtomicField<bool> IP_MASK_REPLY{false};
    AtomicField<bool> IP_MFIB_CEF_INPUT{true};
    AtomicField<bool> IP_MFIB_CEF_OUTPUT{true};
    AtomicField<bool> IP_MFIB_FORWARDING_INPUT{false};
    AtomicField<bool> IP_MFIB_FORWARDING_OUTPUT{false};
    AtomicField<uint16_t> IP_MTU{1500};
    OptionalAtomicField<IncompleteIf> IP_MULTICAST;
    AtomicField<bool> IP_NAT_INSIDE{false};
    AtomicField<bool> IP_NAT_OUTSIDE{false};
    AtomicField<bool> IP_NBAR_PROTOCOL_DISCOVER_IP{false};
    AtomicField<bool> IP_NBAR_PROTOCOL_DISCOVER_IPV6{false};
    RegistryContainer<OspfGlobalInterfaceRegistry> IP_OSPF;
    OptionalAtomicField<IncompleteIf> IP_PIM;
    ValueField<std::string> IP_POLICY_ROUTE_MAP;
    AtomicField<bool> IP_PROXY_ARP{true};
    AtomicField<bool> IP_REDIRECTS{true};
    OptionalAtomicField<IncompleteIf> IP_RIP;
    AtomicField<bool> IP_ROUTE_CACHE{true};
    AtomicField<bool> IP_ROUTE_CACHE_CEF{true};
    AtomicField<bool> IP_ROUTE_CACHE_FLOW{false};
    AtomicField<bool> IP_ROUTE_CACHE_POLICY{false};
    AtomicField<bool> IP_ROUTE_CACHE_SAME_INTERFACE{false};
    OptionalAtomicField<IncompleteIf> IP_RSVP;
    AtomicField<uint16_t> IP_RTP_COMPRESSION_CONNECTIONS{16};
    OptionalAtomicField<IncompleteIf> IP_RTP_HEADER_COMPRESSION;
    AtomicField<uint16_t> IP_TCP_ADJUST_MSS{0};
    AtomicField<uint16_t> IP_TCP_COMPRESSION_CONNECTIONS{16};
    OptionalAtomicField<IncompleteIf> IP_TCP_HEADER_FORMAT;
    ValueField<std::string> IP_TRAFFIC_EXPORT_APPLY;
    AtomicField<uint32_t> IP_VERIFY_UNICAST_NOTIFICATION_DROP_RATE{0};
    OptionalAtomicField<IncompleteIf> IP_VERIFY_UNICAST_REVERSE_PATH;
    OptionalAtomicField<IncompleteIf> IP_VERIFY_UNICAST_REVERSE_PATH_ALLOW_SELF_PING;
    OptionalAtomicField<IncompleteIf> IP_VERIFY_UNICAST_SOURCE_REACHABLE_VIA;
    OptionalAtomicField<IncompleteIf> IP_VRF;
    OptionalAtomicField<types::IPv6Address> IPV6_ADDRESS_LL;
    ListField<InterfaceIPv6Address> IPV6_ADDRESS;
    AtomicField<bool> IPV6_ADDRESS_AUTOCONFIG{false};
    AtomicField<bool> IPV6_ADDRESS_AUTOCONFIG_DEFAULT{false};
    OptionalAtomicField<IncompleteIf> IPV6_ADDRESS_DHCP;
    AtomicField<bool> IPV6_CEF{true};
    OptionalAtomicField<IncompleteIf> IPV6_DHCP;
    AtomicField<bool> IPV6_FLOW_MONITOR{false};
    OptionalAtomicField<::interface::InterfaceKey> IPV6_LIST_SOURCE_LOCATOR;
    AtomicField<bool> IPV6_MFIB_CEF_INPUT{true};
    AtomicField<bool> IPV6_MFIB_CEF_OUTPUT{true};
    AtomicField<bool> IPV6_MFIB_FORWARDING_INPUT{false};
    AtomicField<bool> IPV6_MFIB_FORWARDING_OUTPUT{false};
    AtomicField<bool> IPV6_MFIB_FORWARDING{false};
    AtomicField<uint16_t> IPV6_MTU{1500};
    OptionalAtomicField<IncompleteIf> IPV6_MULTICAST;
    RegistryContainer<NdpRegistry> IPV6_ND;
    RegistryContainer<OspfGlobalInterfaceRegistry> IPV6_OSPF;
    OptionalAtomicField<IncompleteIf> IPV6_PIM;
    ValueField<std::string> IPV6_POLICY_ROUTE_MAP;
    AtomicField<bool> IPV6_REDIRECTS{true};
    OptionalAtomicField<IncompleteIf> IPV6_RIP;
    ValueField<std::string> IPV6_TRAFFIC_FILTER_IN;
    ValueField<std::string> IPV6_TRAFFIC_FILTER_OUT;
    AtomicField<bool> IPV6_VERIFY_UNICAST_REVERSE_PATH{false};
    OptionalAtomicField<IncompleteIf> IPV6_VERIFY_UNICAST_REVERSE_PATH_ACCESS_LIST;
    OptionalAtomicField<IncompleteIf> IPV6_VERIFY_UNICAST_SOURCE_REACHABLE_VIA;
    AtomicField<bool> KEEPALIVE{true};
    AtomicField<uint32_t> KEEPALIVE_PERIOD{10};
    ValueField<std::string> LAN_NAME;
    AtomicField<uint16_t> LOAD_INTERVAL{300};
    AtomicField<bool> LOOPBACK_DRIVER{false};
    AtomicField<bool> LOOPBACK_MAC{false};
    OptionalAtomicField<types::Mac> MAC_ADDRESS;
    OptionalAtomicField<IncompleteIf> MPLS;
    AtomicField<uint16_t> MTU{1500};
    AtomicField<bool> NEGOTIATION_AUTO{true};
    OptionalAtomicField<IncompleteIf> NTP;
    RegistryContainer<OspfGlobalInterfaceRegistry> OSPFV3_DEFAULT;
    [[= config::CB{}]] OwnedListField<OspfInterfaceAfRegistry, uint16_t> OSPFV3;
    OptionalAtomicField<IncompleteIf> RATE_LIMIT;
    OptionalAtomicField<IncompleteIf> RMON;
    ValueField<std::string> SERVICE_POLICY_INPUT;
    ValueField<std::string> SERVICE_POLICY_OUTPUT;
    ValueField<std::string> SERVICE_POLICY_CONTROL;
    AtomicField<bool> SERVICE_POLICY_CONTROL_DEFAULT{false};
    [[= config::CB{}]] AtomicField<bool> SHUTDOWN{true};
    AtomicField<bool> SNMP_IFINDEX_PERSIST{false};
    AtomicField<bool> SNMP_TRAP_IP_VERIFY_DROP_RATE{false};
    AtomicField<bool> SNMP_TRAP_LINK_STATUS{true};
    AtomicField<bool> SNMP_TRAP_LINK_STATUS_PERMIT_DUPLICATES{false};
    ValueField<IncompleteIf> STANDBY;
    AtomicField<uint32_t> TIMEOUT_ABSOLUTE_LIFETIME{0};
    OptionalAtomicField<IncompleteIf> VLAN_ID_DOT1Q;
    ValueField<std::string> VRF_FORWARDING;
    OptionalAtomicField<IncompleteIf> VRRP;
};
}

#endif // INTERFACE_REGISTRY_H
