/**
 * @file GlobalRegistry.h
 * @brief Global configuration registry: system-wide settings and per-VRF containers.
 * @ingroup CONFIG_GLOBAL
 */

/**
 * @defgroup CONFIG_GLOBAL Global Configuration
 * @ingroup CONFIG
 * @brief Configuration schemas for the global system scope and per-VRF containers.
 */

#ifndef GLOBAL_REGISTRY_H
#define GLOBAL_REGISTRY_H

#include <IPAddress.h>
#include "VrfRegistry.h"
#include "registry/TupleSchema.hpp"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/policy/AccessListRegistry.h"
#include "registry/config/policy/RouteMapRegistry.h"
#include "registry/config/policy/PrefixListRegistry.h"

namespace core { class Global; }

namespace config {
struct InterfaceRegistry;
struct NdpBaseRegistry;
struct EigrpNamedRegistry;
struct BgpRegistry;
struct OspfRegistry;
}

#undef IP_TCP
#undef IP_RSVP

/**
 * @brief Naming convention for multilink bundle interfaces.
 * @ingroup CONFIG_GLOBAL
 */
namespace config
{
enum class GlobalMultilinkBundleName { AUTHENTICATED, BOTH, ENDPOINT, RFC, COUNT };
}

/**
 * @brief IP address pool allocation strategy.
 * @ingroup CONFIG_GLOBAL
 */
namespace config
{
enum class GlobalAddressPoolMode { DHCP_POOL, DHCP_PROXY_CLIENT, LOCAL, COUNT };
}

/**
 * @brief Scope of gratuitous ARP announcements sent on interface events.
 * @ingroup CONFIG_GLOBAL
 */
namespace config
{
enum class GlobalGratuitousType { LOCAL, NONE, ALL, COUNT };
}

/**
 * @brief IP protocol number aliases used in extended ACL protocol matching.
 * @ingroup CONFIG_GLOBAL
 */
namespace config
{
enum class GlobalExtendedAclType : uint8_t
{
    IP = 0,
    ICMP = 1,
    IGMP = 2,
    IP_IN_IP = 4,
    TCP = 6,
    UDP = 17,
    GRE = 47,
    ESP = 50,
    AHP = 51,
    EIGRP = 88,
    OSPF = 89,
    NOS = 94,
    PIM = 103,
    PCP = 108,
    COUNT,
};
}

/**
 * @brief DSCP codepoint values for QoS classification in ACL matching.
 * @ingroup CONFIG_GLOBAL
 */
namespace config
{
enum class GlobalDscp : uint8_t
{
    AF11 = 0b001010,
    AF12 = 0b001100,
    AF13 = 0b001110,
    AF21 = 0b010010,
    AF22 = 0b010100,
    AF23 = 0b010110,
    AF31 = 0b011010,
    AF32 = 0b011100,
    AF33 = 0b011110,
    AF41 = 0b100010,
    AF42 = 0b100100,
    AF43 = 0b100110,
    DSCP_CS1 = 0b001000,
    DSCP_CS2 = 0b010000,
    DSCP_CS3 = 0b011000,
    DSCP_CS4 = 0b100000,
    DSCP_CS5 = 0b101000,
    DSCP_CS6 = 0b110000,
    DSCP_CS7 = 0b111000,
    DF = 000000,
    EF = 0b101110,
    COUNT,
};
}

/**
 * @brief IP header option types for extended ACL matching.
 * @ingroup CONFIG_GLOBAL
 */
namespace config
{
enum class GlobalIPOption : uint8_t
{
    option = 1,
    COUNT,
};
}

namespace config
{
struct [[= config::TupleSchema{}]] GlobalIPExtendedAcl
{
    uint32_t sequence{};
    bool permit{};
    types::IPv4Prefix source{};
    types::IPv4Prefix destination{};
    bool log{};
    bool logInput{};
    config::GlobalDscp dscp{};
    bool fragments{};
    bool operator==(const GlobalIPExtendedAcl&) const = default;
};
}

namespace config
{
struct [[= config::TupleSchema{}]] GlobalIPv6Neighbor
{
    types::IPv6Address address{};
    ::interface::InterfaceKey iface{};
    types::Mac mac{};
    bool operator==(const GlobalIPv6Neighbor&) const = default;
};
}

namespace config
{
struct [[= config::TupleSchema{}]] GlobalLineRange
{
    uint16_t start{};
    uint16_t end{};
    bool operator==(const GlobalLineRange&) const = default;
};
}


namespace config
{
struct GlobalRegistry : public Registry<GlobalRegistry>
{
    using ContextType = core::Global;
    AtomicField<bool> ARCHIVE{false};
    ValueField<std::string> BANNER;
    ValueField<std::string> BANNER_CONFIG_SAVE;
    ValueField<std::string> BANNER_EXEC;
    ValueField<std::string> BANNER_INCOMING;
    ValueField<std::string> BANNER_LOGIN;
    ValueField<std::string> BANNER_MOTD;
    ValueField<std::string> BANNER_PROMPT_TIMEOUT;
    AtomicField<uint16_t> BFD_SLOW_TIMERS{0};
    OwnedListField<EmptyRegistry, std::string> BFD_SINGLE_HOP_TEMPLATES;
    ListField<Incomplete> CEF_TABLE;
    ListField<Incomplete> CLASS_MAP;
    AtomicField<bool> CLOCK_CALENDAR_VALID{false};
    ListField<Incomplete> CLOCK_SUMMER_TIME;
    ListField<Incomplete> CLOCK_TIME_ZONE;
    AtomicField<uint16_t> CONFIG_REGISTER{0x2102};
    AtomicField<bool> CONTROL_PLANE{false};
    ListField<Incomplete> CRYPTO;
    OwnedListField<EmptyRegistry, std::string> EAP_PROFILE;
    ListField<Incomplete> ENABLE_PASSWORD;
    ListField<Incomplete> ENABLE_SECRET;
    OwnedListField<EmptyRegistry, std::string> FLOW_EXPORTER;
    OwnedListField<EmptyRegistry, std::string> FLOW_MONITOR;
    OwnedListField<EmptyRegistry, std::string> FLOW_RECORD;
    OwnedListField<EmptyRegistry, std::string> FLOW_SAMPLER_MAP;
    ValueField<std::string> HOSTNAME;
    [[= config::CB{}]] OwnedListField<config::InterfaceRegistry, ::interface::InterfaceKey> INTERFACE;
    OwnedListField<config::ExtendedACLRegistry, std::string> IP_ACCESS_LIST_EXTENDED;
    AtomicField<bool> IP_ACCESS_LIST_HELPER_EGRESS_CHECK{false};
    AtomicField<uint32_t> IP_ACCESS_LIST_LOG_UPDATE_THRESHOLD{0};
    AtomicField<bool> IP_ACCESS_LIST_LOGGING_HASH_GENERATION{false};
    AtomicField<uint32_t> IP_ACCESS_LIST_LOGGING_INTERVAL{0};
    AtomicField<bool> IP_ACCESS_LIST_MATCH_LOCAL_TRAFFIC{false};
    ValueField<Incomplete> IP_ACCESS_LIST_ROLE_BASED;
    OwnedListField<config::StandardACLRegistry, std::string> IP_ACCESS_LIST_STANDARD;
    ListField<Incomplete> IP_ACCOUNTING_LIST;
    AtomicField<bool> IP_ACCOUNTING_THRESHOLD{false};
    AtomicField<bool> IP_ACCOUNTING_TRANSITS{false};
    AtomicField<bool> IP_ADDRESS_POOL_DHCP{false};
    AtomicField<bool> IP_ADDRESS_POOL_DHCP_PROXY{false};
    AtomicField<bool> IP_ADDRESS_POOL_LOCAL{true};
    AtomicField<int> IP_ARP_GRATUITOUS{true};
    AtomicField<bool> IP_ARP_INCOMPLETE{true};
    OptionalAtomicField<uint32_t> IP_ARP_INCOMPLETE_ENTRIES;
    AtomicField<uint32_t> IP_ARP_INCOMPLETE_RETRY{3};
    AtomicField<bool> IP_ARP_PROXY{false};
    AtomicField<uint32_t> IP_ARP_QUEUE{512};
    ListField<Incomplete> IP_AS_PATH_ACCESS_LIST;
    AtomicField<bool> IP_BGP_COMMUNITY_NEW_FORMAT{false};
    ListField<Incomplete> IP_CEF;
    ListField<Incomplete> IP_CLASSLESS;
    ListField<Incomplete> IP_COMMUNITY_LIST;
    OptionalAtomicField<uint32_t> IP_DEFAULT_NETWORK;
    AtomicField<bool> IP_DEFAULT_GATEWAY{false};
    ListField<Incomplete> IP_DHCP;
    ListField<Incomplete> IP_DHCP_CLIENT;
    ListField<Incomplete> IP_DHCP_RELAY;
    ListField<Incomplete> IP_DHCP_SERVER;
    AtomicField<bool> IP_DOMAIN_LOOKUP_NSAP{false};
    AtomicField<bool> IP_DOMAIN_LOOKUP_RECURSIVE{false};
    ValueField<std::string> IP_DOMAIN_MULTICAST;
    AtomicField<bool> IP_DOMAIN_RECURSIVE_ALLOW_SOA{false};
    AtomicField<uint8_t> IP_DOMAIN_RECURSIVE_RETRY{0};
    AtomicField<uint8_t> IP_DOMAIN_RETRY{0};
    AtomicField<bool> IP_DOMAIN_ROUND_ROBIN{false};
    AtomicField<uint16_t> IP_DOMAIN_TIMEOUT{0};
    OwnedListField<EmptyRegistry, std::string> IP_EXPLICIT_PATH_IDENTIFIER;
    OwnedListField<EmptyRegistry, int> IP_EXPLICIT_PATH_NAME;
    ListField<Incomplete> IP_EXTCOMMUNITY_LIST;
    ListField<Incomplete> IP_FLOW_AGGREGATION_CACHE;
    AtomicField<uint32_t> IP_FLOW_CACHE_ENTRIES{4096};
    ListField<Incomplete> IP_FLOW_CACHE_MPLS;
    AtomicField<uint8_t> IP_FLOW_CACHE_TIMEOUT_ACTIVE{30};
    AtomicField<uint8_t> IP_FLOW_CACHE_TIMEOUT_INACTIVE{15};
    AtomicField<bool> IP_FLOW_CAPTURE_FRAGMENT_OFFSET{false};
    AtomicField<bool> IP_FLOW_CAPTURE_ICMP{false};
    AtomicField<bool> IP_FLOW_CAPTURE_IP_ID{false};
    AtomicField<bool> IP_FLOW_CAPTURE_MAC{false};
    AtomicField<bool> IP_FLOW_CAPTURE_PACKET_LENGTH{false};
    AtomicField<bool> IP_FLOW_CAPTURE_TTL{false};
    AtomicField<bool> IP_FLOW_CAPTURE_VLAN_ID{false};
    AtomicField<bool> IP_FLOW_CAPTURE_EGRESS_INPUT_INTERFACE{false};
    ListField<Incomplete> IP_FLOW_EXPORT_DESTINATION;
    ValueField<::interface::InterfaceKey> IP_FLOW_EXPORT_SOURCE;
    AtomicField<bool> IP_FLOW_EXPORT_TEMPLATE_OPTIONS_EXPORT_STATS{false};
    AtomicField<uint16_t> IP_FLOW_EXPORT_TEMPLATE_OPTIONS_REFRESH_RATE{0};
    AtomicField<uint16_t> IP_FLOW_EXPORT_TEMPLATE_OPTIONA_TIMEOUT_RATE{0};
    AtomicField<uint16_t> IP_FLOW_EXPORT_TEMPLATE_REFRESH_RATE{0};
    AtomicField<uint16_t> IP_FLOW_EXPORT_TEMPLATE_TIMEOUT_RATE{0};
    AtomicField<uint8_t> IP_FLOW_EXPORT_VERSION{5};
    AtomicField<bool> IP_FLOW_EXPORT_VERSION_BGP_NEXT_HOP{false};
    AtomicField<bool> IP_FLOW_EXPORT_VERSION_ORIGIN_AS{false};
    AtomicField<bool> IP_FLOW_EXPORT_VERSION_PEER_AS{false};
    AtomicField<bool> IP_FLOW_TOP_TALKERS{false};
    AtomicField<bool> IP_HOSTNAME_STRICT{false};
    ListField<Incomplete> IP_HTTP;
    AtomicField<uint32_t> IP_ICMP_RATE_LIMIT_UNREACHABLE_PER_MS{0};
    AtomicField<bool> IP_ICMP_RATE_LIMIT_UNREACHABLE_DF{false};
    AtomicField<bool> IP_ICMP_RATE_LIMIT_UNREACHABLE_LOG{false};
    AtomicField<uint32_t> IP_ICMP_RATE_LIMIT_UNREACHABLE_TRIGGER{0};
    AtomicField<uint32_t> IP_ICMP_RATE_LIMIT_UNREACHABLE_LOG_PER_MS{0};
    AtomicField<bool> IP_ICMP_REDIRECT_HOST{false};
    AtomicField<bool> IP_ICMP_REDIRECT_SUBNET{false};
    ValueField<::interface::InterfaceKey> IP_KERBEROS_SOURCE_INTERFACE;
    ValueField<std::string> IP_LOCAL_POLICY_ROUTE_MAP;
    ListField<Incomplete> IP_LOCAL_POOL;
    AtomicField<bool> IP_MFIB{false};
    ListField<Incomplete> IP_NAT;
    ListField<Incomplete> IP_NBAR;
    AtomicField<bool> IP_OSPF_NAME_LOOKUP{false};
    ListField<Incomplete> IP_POLICY_LIST;
    OwnedListField<config::PrefixListRegistry<types::IPv4Prefix>, std::string> IP_PREFIX_LIST;
    AtomicField<uint32_t> IP_REFLEXIVE_LIST_TIMEOUT{0};
    AtomicField<bool> IP_ROUTING{true};
    ListField<Incomplete> IP_ROUTING_PROTOCOL_PURGE_INTERFACE;
    ListField<Incomplete> IP_RSVP;
    AtomicField<bool> IP_SCP_SERVER{false};
    AtomicField<uint8_t> IP_SECURITY_ESO_INFO_SOURCE{0};
    AtomicField<uint8_t> IP_SECURITY_ESO_INFO_MAX_C_BYTES{0};
    AtomicField<uint8_t> IP_SECURITY_ESO_INFO_DEFAULT_BIT{0};
    ListField<Incomplete> IP_SLA;
    ListField<Incomplete> IP_SSH;
    AtomicField<bool> IP_STICKY_ARP{false};
    AtomicField<bool> IP_SUBNET_ZERO{false};
    ValueField<::interface::InterfaceKey> IP_TACACS_SOURCE_INTERFACE;
    ListField<Incomplete> IP_TCP;
    ListField<Incomplete> IP_TELNET;
    ListField<Incomplete> IP_TFTP;
    ValueField<std::string> IP_TRAFFIC_EXPORT_PROFILE;
    AtomicField<uint16_t> IP_VERIFY_DROP_RATE_COMPUTE_INTERVAL{0};
    AtomicField<uint16_t> IP_VERIFY_DROP_RATE_COMPUTE_WINDOW{0};
    AtomicField<uint16_t> IP_VERIFY_DROP_RATE_NOTIFY_HOLD_DOWN{0};
    OwnedListField<EmptyRegistry, std::string> IP_VRF;
    OwnedListField<config::ExtendedACLRegistry, std::string> IPV6_ACCESS_LIST;
    AtomicField<uint32_t> IPV6_ACCESS_LIST_LOG_UPDATE_THRESHOLD{0};
    OwnedListField<EmptyRegistry, std::string> IPV6_ACCESS_LIST_ROLE_BASED;
    ListField<Incomplete> IPV6_CEF;
    ListField<Incomplete> IPV6_DHCP;
    ListField<Incomplete> IPV6_DHCP_CLIENT;
    ListField<Incomplete> IPV6_DHCP_RELAY;
    AtomicField<bool> IPV6_FLOWSET{false};
    ListField<Incomplete> IPV6_GENERAL_PREFIX;
    AtomicField<uint8_t> IPV6_HOP_LIMIT{64};
    ListField<Incomplete> IPV6_HOST;
    AtomicField<uint32_t> IPV6_ICMP_ERROR_INTERVAL{0};
    AtomicField<uint16_t> IPV6_ICMP_BUCKET_SIZE{0};
    ValueField<std::string> IPV6_LOCAL_POLICY_ROUTE_MAP;
    AtomicField<bool> IPV6_MFIB{false};
    RegistryContainer<config::NdpBaseRegistry> IPV6_ND;
    ListField<GlobalIPv6Neighbor> IPV6_NEIGHBOR;
    AtomicField<bool> IPV6_OSPF_NAME_LOOKUP{false};
    OwnedListField<config::PrefixListRegistry<types::IPv6Prefix>, std::string> IPV6_PREFIX_LIST;
    ListField<Incomplete> IPV6_PREFIX_POOL;
    ValueField<::interface::InterfaceKey> IPV6_RADIUS_SOURCE_INTERFACE;
    AtomicField<uint16_t> IPV6_SPD_QUEUE_MAX_THRESHOLD{0};
    AtomicField<uint16_t> IPV6_SPD_QUEUE_MIN_THRESHOLD{0};
    ValueField<::interface::InterfaceKey> IPV6_TACACS_SOURCE_INTERFACE;
    AtomicField<bool> IPV6_TRAFFIC_INTERFACE_STATISTICS{false};
    AtomicField<bool> IPV6_TRAFFIC_INTERFACE_STATISTICS_UNCLEARABLE{false};
    ListField<Incomplete> KERBEROS;
    OwnedListField<EmptyRegistry, std::string> KEY_CHAIN;
    ValueField<std::string> KEY_CONFIG_KEY;
    ListField<Incomplete> KRON;
    AtomicField<bool> L2_PSEUDOWIRE_ROUTING{false};
    OptionalAtomicField<uint32_t> L2_ROUTER_ID;
    ListField<Incomplete> L2_VFI;
    OwnedListField<EmptyRegistry, std::string> L2VPN_PSEUDOWIRE_STATIC_OAM_CLASS;
    ListField<Incomplete> L2VPN_VFI_CONTEXT;
    ListField<Incomplete> L2VPN_XCONNECT_CONTEXT;
    OwnedListField<EmptyRegistry, std::string> L3VPN_ENCAPSULATION_IP_PROFILE;
    ValueField<GlobalLineRange> LINE_RANGE;
    OwnedListField<EmptyRegistry, uint16_t> LINE_AUX;
    OwnedListField<EmptyRegistry, uint16_t> LINE_CONSOLE;
    OwnedListField<EmptyRegistry, uint16_t> LINE_VTY;
    ListField<Incomplete> LOGGING;
    AtomicField<uint16_t> LOGIN_BLOCK_FOR_TIME{0};
    AtomicField<uint16_t> LOGIN_BLOCK_FOR_ATTEMPTS{0};
    AtomicField<uint16_t> LOGIN_BLOCK_FOR_WITHIN{0};
    AtomicField<uint8_t> LOGIN_DELAY{0};
    AtomicField<bool> LOGIN_ON_FAILURE{false};
    AtomicField<bool> LOGIN_ON_FAILURE_LOG{false};
    AtomicField<uint16_t> LOGIN_ON_FAILURE_LOG_EVERY{0};
    AtomicField<bool> LOGIN_ON_SUCCESS{false};
    AtomicField<bool> LOGIN_ON_SUCCESS_LOG{false};
    AtomicField<uint16_t> LOGIN_ON_SUCCESS_LOG_EVERY{0};
    ValueField<std::string> LOGIN_QUITE_MODE_ACCESS_CLASS;
    ValueField<std::string> LOGIN_STRING_NAME;
    ValueField<std::string> LOGIN_STRING_LINE;
    AtomicField<bool> MLS_RP_IP{false};
    AtomicField<bool> MLS_RP_IP_INPUT_ACL{false};
    AtomicField<bool> MLS_RP_IP_ROUTE_MAP{false};
    OptionalAtomicField<uint32_t> MLS_RP_NDE_ADDRESS;
    ListField<Incomplete> MONITOR_EVENT_TRACE;
    ListField<Incomplete> MPLS;
    ListField<Incomplete> NETCONF_FORMAT;
    AtomicField<uint16_t> NETCONF_LOCKTIME{0};
    AtomicField<uint32_t> NETCONF_MAX_MESSAGE{0};
    AtomicField<uint8_t> NETCONF_MAX_SESSIONS{0};
    ListField<Incomplete> NTP;
    OwnedListField<EmptyRegistry, std::string> OBJECT_GROUP_SECURITY;
    AtomicField<bool> PASSWORD_ENCRYPTION_AES{false};
    AtomicField<bool> PASSWORD_LOGGING{false};
    ListField<Incomplete> POLICY_MAP;
    ListField<Incomplete> PRIVILEGED;
    AtomicField<bool> QOS_POLICE_ORDER_PARENT_FIRST{false};
    AtomicField<int> QOS_SHAME_TIMER{0};
    OwnedListField<config::RouteMapRegistry, std::string> ROUTE_MAP;
    OwnedListField<EmptyRegistry, std::string> ROUTE_TAG_LIST;
    AtomicField<bool> ROUTE_TAG_NOTATION_DOTTED_DECIMAL{false};
    [[= config::CB{}]] [[= config::VB{}]] OwnedListField<config::BgpRegistry, uint32_t> ROUTER_BGP;
    [[= config::CB{}]] OwnedListField<config::EigrpNamedRegistry, uint16_t> ROUTER_EIGRP;
    [[= config::CB{}]] OwnedListField<config::OspfRegistry, uint16_t> ROUTER_OSPFV3;
    OwnedListField<EmptyRegistry, std::string> SAMPLER;
    OwnedListField<EmptyRegistry, std::string> SASL_PROFILE;
    ListField<Incomplete> SCRIPTING_TCL_ENCDIR;
    ListField<Incomplete> SCRIPTING_TCL_INIT;
    OptionalAtomicField<uint32_t> SCRIPTING_TCL_LOW_MEMORY;
    AtomicField<uint16_t> SECURITY_AUTH_FAILURE_RATE_THRESHOLD{0};
    AtomicField<bool> SECURITY_AUTH_FAILURE_RATE_THRESHOLD_LOG{false};
    AtomicField<uint8_t> SECURITY_PASSWORDS_MIN_LENGTH{0};
    ListField<Incomplete> SERVICE;
    ValueField<std::string> SERVICE_POLICY_TYPE_CONTROL;
    AtomicField<bool> SNMP_IFMIB_IFALIAS_LONG{false};
    AtomicField<bool> SNMP_IFMIB_IFINDEX_PERSIST{false};
    AtomicField<bool> SNMP_IFMIB_TRAP_THROTTLE{false};
    ListField<Incomplete> SNMP_MIB;
    ListField<Incomplete> SNMP_SERVER;
    AtomicField<bool> STANDBY_BFD_ALL_INTERFACES{false};
    AtomicField<bool> STANDBY_REDIRECTS{false};
    ListField<Incomplete> TACACS_SERVER;
    OwnedListField<EmptyRegistry, std::string> TIME_RANGE;
    ListField<Incomplete> TRACK_OBJECT;
    AtomicField<uint32_t> TRACK_RESOLUTION_IP_ROUTE_BGP{0};
    AtomicField<uint32_t> TRACK_RESOLUTION_IP_ROUTE_EIGRP{0};
    AtomicField<uint32_t> TRACK_RESOLUTION_IP_ROUTE_OSPF{0};
    AtomicField<uint32_t> TRACK_RESOLUTION_IP_ROUTE_STATIC{0};
    ListField<Incomplete> USERNAME;
    [[= config::CB{}]] OwnedListField<config::VrfRegistry, std::string> VRF_CONFIGS;
    OwnedListField<EmptyRegistry, std::string> VRF_LIST;
    ListField<Incomplete> VRF_SELECTION;
    AtomicField<bool> WARM_REBOOT{false};
    AtomicField<uint8_t> WARM_REBOOT_COUNT{0};
    AtomicField<uint8_t> WARM_REBOOT_UPTIME{0};
    AtomicField<bool> XCONNECT_LOGGING_PSEUDOWIRE_STATUS{false};
    AtomicField<bool> XCONNECT_LOGGING_REDUNDANCY{false};
};
}

#endif // GLOBAL_REGISTRY_H
