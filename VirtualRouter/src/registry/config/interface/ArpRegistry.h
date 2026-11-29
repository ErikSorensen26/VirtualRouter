/**
 * @file ArpRegistry.h
 * @brief Per-interface ARP configuration schema (timeouts, probing, and authorization).
 * @ingroup CONFIG_INTERFACE
 */

#ifndef ARP_REGISTRY_H
#define ARP_REGISTRY_H

#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"


namespace config
{
/**
 * @brief Per-interface ARP configuration fields.
 * @ingroup CONFIG_INTERFACE
 */
struct ArpRegistry : public Registry<ArpRegistry>
{
    AtomicField<bool> AUTHORIZED{false};
    AtomicField<uint32_t> LOG_THRESHOLD_ENTRIES{32};
    AtomicField<bool> PACKET_PRIORITY{true};
    AtomicField<uint8_t> PROBE_INTERVAL{30};
    AtomicField<uint8_t> PROBE_COUNT{2};
    AtomicField<uint32_t> TIMEOUT{14400};
};
}

#endif // ARP_REGISTRY_H
