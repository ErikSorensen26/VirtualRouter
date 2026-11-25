/**
 * @file NdpRegistry.h
 * @brief Per-interface and global NDP configuration schema (RA, NUD, DAD, prefixes).
 * @ingroup CONFIG_INTERFACE
 */

#ifndef NDP_REGISTRY_H
#define NDP_REGISTRY_H

#include "types/IPAddress.h"
#include "registry/schema/EnumSchema.hpp"
#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"

namespace config
{
enum class NdpPreference { HIGH, MEDIUM, LOW };
}


namespace config
{
/**
 * @brief Global NDP cache and resolution tuning parameters.
 * @ingroup CONFIG_INTERFACE
 */
struct NdpBaseRegistry : public Registry<NdpBaseRegistry>
{
    AtomicField<uint16_t> CACHE_EXPIRE{14400};
    AtomicField<bool> CACHE_REFRESH{false};
    OptionalAtomicField<uint32_t> CACHE_INTERFACE_LIMIT;
    AtomicField<uint16_t> CACHE_INTERFACE_LIMIT_LOG_RATE{1};
    AtomicField<uint16_t> DAD_TIME{1000};
    AtomicField<bool> HOST_MODE_STRICT{false};
    AtomicField<uint16_t> NSF_CONVERGENCE_TIME{30};
    AtomicField<uint16_t> NSF_DAD_SUPPRESS{60};
    AtomicField<uint16_t> NSF_THROTTLE_RESOLUTIONS{512};
    AtomicField<uint16_t> NUD_LIMIT{400};
    OptionalAtomicField<uint16_t> NUD_REFRESH_PERIOD;
    AtomicField<uint32_t> REACHABLE_TIME{300000};
    AtomicField<uint8_t> RESOLUTION_DATA_LIMIT{16};
    AtomicField<bool> ROUTE_OWNER{false};
};
}


namespace config
{
/**
 * @brief Per-prefix RA advertisement parameters (lifetime, autoconfig flags, on-link).
 * @ingroup CONFIG_INTERFACE
 */
struct NdpEntryRegistry : public Registry<NdpEntryRegistry>
{
    OptionalAtomicField<uint32_t> VALID_LIFETIME;
    OptionalAtomicField<uint32_t> PREFERRED_LIFETIME;
    AtomicField<bool> NO_AUTOCONFIG{true};
    AtomicField<bool> NO_ONLINK{true};
    AtomicField<bool> NO_RTR_ADDRESS{false};
    AtomicField<bool> OFF_LINK{false};
    AtomicField<bool> NO_ADVERTISE{false};
};
}


namespace config
{
/**
 * @brief Per-interface NDP configuration fields (RA generation, DAD, NUD, prefix table).
 * @ingroup CONFIG_INTERFACE
 */
struct NdpRegistry : public Registry<NdpRegistry>
{
    RegistryContainer<NdpBaseRegistry> BASE;
    AtomicField<bool> ADVERTISEMENT_INTERVAL{false};
    AtomicField<bool> AUTOCONFIG_DEFAULT_ROUTE{false};
    AtomicField<bool> AUTOCONFIG_PREFIX{false};
    AtomicField<uint16_t> DAD_ATTEMPTS{1};
    AtomicField<bool> DESTINATION_GUARD{false};
    AtomicField<bool> MANAGED_CONFIG_FLAG{false};
    AtomicField<bool> NA_GLEAN{false};
    AtomicField<uint32_t> NS_INTERVAL{1000};
    AtomicField<bool> NUD_IGP{false};
    AtomicField<uint8_t> NUD_RETRY{1};
    AtomicField<uint16_t> NUD_RETRY_INTERVAL{1000};
    AtomicField<uint8_t> NUD_RETRY_ATTEMPTS{3};
    AtomicField<uint16_t> NUD_FINAL_WAIT{60000};
    AtomicField<bool> OTHER_CONFIG_FLAG{false};
    OwnedListField<NdpEntryRegistry, types::IPv6Prefix> PREFIX_ENTRIES;
    RegistryContainer<NdpEntryRegistry> PREFIX_DEFAULTS;
    AtomicField<bool> PREFIX_FRAMED_IPV6_PREFIX{false};
    AtomicField<bool> RA_HOP_LIMIT_UNSPECIFIED{false};
    AtomicField<uint32_t> RA_INTERVAL{200000};
    AtomicField<uint32_t> RA_MIN_INTERVAL{150000};
    AtomicField<uint16_t> RA_LIFETIME{1800};
    AtomicField<bool> RA_MTU_SUPPRESS{false};
    AtomicField<bool> RA_SUPPRESS{false};
    AtomicField<bool> RA_SUPPRESS_ALL{false};
    AtomicField<config::NdpPreference> ROUTER_PREFERENCE{config::NdpPreference::MEDIUM};
};
}

#endif // NDP_REGISTRY_H
