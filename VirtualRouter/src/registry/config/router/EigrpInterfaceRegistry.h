/**
 * @file EigrpInterfaceRegistry.h
 * @brief EIGRP interface-specific configuration registry.
 * @ingroup EIGRP
 *
 * Defines per-interface EIGRP parameters including metric components
 * (bandwidth, delay, reliability, load, MTU), timers (hello, hold),
 * and interface-level options (passive, summarization).
 */

#ifndef EIGRP_INTERFACE_REGISTRY_H
#define EIGRP_INTERFACE_REGISTRY_H

#include <string>
#include "types/IPAddress.h"

#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "registry/schema/EnumSchema.hpp"

namespace routing::eigrp { class EigrpInterface; }

namespace config
{
enum class EigrpAuthType : uint16_t
{
    NONE = 0x0000,
    MD5 = 0x0002,
    SHA256 = 0x0003
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] EigrpSummaryAddress
{
    types::IPPrefix prefix{};
    std::optional<std::string> leakMap{};
    bool operator==(const EigrpSummaryAddress&) const = default;
};
}

namespace config
{
/**
 * @brief Per-interface EIGRP configuration fields (authentication, timers, dampening, passive, summarization).
 * @ingroup EIGRP
 */
struct EigrpInterfaceRegistry : public Registry<EigrpInterfaceRegistry>
{
    using ContextTypes = Contexts<routing::eigrp::EigrpInterface>;
    OptionalAtomicField<uint8_t> ADD_PATHS;
    ValueField<std::string> AUTHENTICATION_KEYCHAIN;
    AtomicField<config::EigrpAuthType> AUTHENTICATION_MODE{config::EigrpAuthType::NONE};
    AtomicField<uint32_t> BANDWIDTH_PERCENTAGE{50};
    AtomicField<bool> BFD{false};
    AtomicField<bool> DAMPENING_CHANGE{false};
    AtomicField<uint8_t> DAMPENING_CHANGE_PERCENT{50};
    AtomicField<bool> DAMPENING_INTERVAL{false};
    AtomicField<uint16_t> DAMPENING_INTERVAL_TIME{30};
    AtomicField<uint16_t> HELLO_INTERVAL{5};
    AtomicField<uint16_t> HOLD_TIME{15};
    AtomicField<bool> NEXT_HOP_SELF{false};
    [[= config::CB{}]] AtomicField<bool> PASSIVE_INTERFACE{false};
    [[= config::CB{}]] AtomicField<bool> SHUTDOWN{false};
    AtomicField<bool> SPLIT_HORIZON{true};
    [[= config::CB{}]] ListField<EigrpSummaryAddress> SUMMARY_ADDRESS;
};
}

#endif // EIGRP_INTERFACE_REGISTRY_H
