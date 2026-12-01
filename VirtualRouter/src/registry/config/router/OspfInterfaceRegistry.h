/**
 * @file OspfInterfaceRegistry.h
 * @brief OSPF interface-specific configuration registry.
 * @ingroup OSPF
 */

#ifndef OSPF_INTERFACE_REGISTRY_H
#define OSPF_INTERFACE_REGISTRY_H

#include <optional>

#include "registry/config/ConfigTypes.hpp"
#include "types/IPAddress.h"
#include "registry/config/RegistryContainer.hpp"
#include "registry/schema/EnumSchema.hpp"
#include "registry/schema/TupleSchema.hpp"

#include "registry/config/FieldAccessor.hpp" // IWYU pragma: keep

namespace routing::ospf { class OspfInterface; class OspfInterfaceBase; }

namespace config
{
enum class OspfNetworkType
{
    BROADCAST,
    NON_BROADCAST,
    POINT_TO_MULTIPOINT,
    POINT_TO_MULTIPOINT_BROADCAST,
    POINT_TO_POINT
};
}

namespace config
{
enum class OspfAuthType : uint8_t
{
    NULL_AUTH = 0,
    SIMPLE = 1,
    CRYPTO = 2
};
}

namespace config::ospf
{
enum class IPsecAuthType { NULL_AUTH, MD5, SHA1 };
}

namespace config::ospf
{
enum class IPsecEncryptType { NULL_TYPE, _3DES, AES_CBC_128, AES_CBC_192, AES_CBC_256, DES };
}


namespace config
{
struct OspfInterfaceBaseRegistry : public Registry<OspfInterfaceBaseRegistry>
{
    using ContextTypes = Contexts<routing::ospf::OspfInterfaceBase>;
    [[= config::CB{}]] OptionalAtomicField<uint16_t> DEAD_INTERVAL;
    [[= config::CB{}]] OptionalAtomicField<uint16_t> HELLO_INTERVAL;
    [[= config::CB{}]] OptionalAtomicField<uint8_t> HELLO_MULTIPLIER;
    AtomicField<uint16_t> RETRANSMIT_INTERVAL{5};
    AtomicField<uint16_t> TRANSMIT_DELAY{1};
    OptionalAtomicField<bool> TTL_SEC;
    AtomicField<uint8_t> TTL_SEC_HOPS{1};
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfNeighbor
{
    types::IPAddress address{};
    IgnoreCompare<std::optional<uint16_t>> cost{};
    IgnoreCompare<bool> databaseFilter{};
    IgnoreCompare<std::optional<uint16_t>> pollInterval{};
    IgnoreCompare<std::optional<uint8_t>> priority{};
    bool operator==(const OspfNeighbor&) const = default;
};
}

namespace config
{
/**
 * @brief Per-interface OSPF configuration fields (cost, network type, DR priority, neighbors).
 * @ingroup OSPF
 */
struct OspfInterfaceRegistry : public Registry<OspfInterfaceRegistry>
{
    using ContextTypes = Contexts<routing::ospf::OspfInterface>;
    RegistryContainer<OspfInterfaceBaseRegistry> BASE;
    AtomicField<bool> BFD{false};
    [[= config::CB{}]] OptionalAtomicField<uint16_t> COST;
    AtomicField<bool> DATABASE_FILTER{false};
    [[= config::CB{}]] AtomicField<bool> DEMAND_CIRCUIT{false};
    [[= config::CB{}]] AtomicField<bool> DEMAND_CIRCUIT_IGNORE{false};
    [[= config::CB{}]] AtomicField<bool> FLOOD_REDUCTION{false};
    AtomicField<bool> GRACEFUL_RESTART_HELPER{true};
    AtomicField<bool> MTU_IGNORE{false};
    [[= config::CB{}]] ListField<OspfNeighbor> NEIGHBOR;
    [[= config::CB{}]] AtomicField<OspfNetworkType> NETWORK{OspfNetworkType::BROADCAST};
    [[= config::CB{}]] AtomicField<uint8_t> PRIORITY{1};
    [[= config::CB{}]] AtomicField<bool> PASSIVE{false};
};
}

namespace config
{
/**
 * @brief IPsec (SPI, auth/encryption type and keys) fields for an OSPFv3 interface or virtual link.
 *
 * A tuple rather than a sub-registry: every member is one command line's
 * worth of trailing clauses (`spi <N> esp <enc-type> <enc-key> <auth-type>
 * <auth-key>`), typed in a fixed order the grammar alone decides -- exactly
 * TupleStaging.hpp's model (stage each member as its own token is parsed,
 * commit once), not ConfigRegistry's independent, declaration-order-visited
 * fields. See writeTupleLine in ConfigSerializer.cpp for why a sub-registry's own field-order
 * serialization (emitChainedScalar) cannot reconstruct a line whose typed
 * order differs from field-declaration order, which this schema's own typed
 * order does (spi, esp <enc-type> <enc-key>, then <auth-type> <auth-key>).
 * @ingroup OSPF
 */
struct [[= schema::TupleSchema{}]] OspfIPsec
{
    std::optional<uint32_t> spi{};
    ospf::IPsecEncryptType encryptionType{};
    std::string encryptionKey{};
    ospf::IPsecAuthType authenticationType{};
    std::string authenticationKey{};
    bool operator==(const OspfIPsec&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] OspfMessageDigestKey
{
    uint8_t keyId{};
    IgnoreCompare<std::string> digest{};
    bool operator==(const OspfMessageDigestKey&) const = default;
};
}

namespace config
{
/**
 * @brief OSPFv2-style authentication fields (key, message-digest keys) for a global interface config.
 * @ingroup OSPF
 */
struct OspfGlobalInterfaceBaseRegistry : public Registry<OspfGlobalInterfaceBaseRegistry>
{
    using ContextTypes = Contexts<routing::ospf::OspfInterfaceBase>;
    [[= config::CB{}]] OptionalAtomicField<uint16_t> DEAD_INTERVAL;
    [[= config::CB{}]] OptionalAtomicField<uint16_t> HELLO_INTERVAL;
    AtomicField<uint8_t> INSTANCE_ID{0};
    OptionalAtomicField<OspfAuthType> AUTHENTICATION_TYPE;
    OptionalAtomicField<uint64_t> AUTHENTICATION_KEY;
    [[= config::CB{}]] ListField<OspfMessageDigestKey> MESSAGE_DIGEST_KEYS;
    AtomicField<bool> MESSAGE_DIGEST_ENCRYPT{false};
};
}

namespace config
{
/**
 * @brief Per-interface OSPF process binding: area/process assignment, IPsec, and per-process config.
 * @ingroup OSPF
 */
struct OspfGlobalInterfaceRegistry : public Registry<OspfGlobalInterfaceRegistry>
{
    using ContextTypes = Contexts<routing::ospf::OspfInterface>;
    RegistryContainer<OspfInterfaceRegistry> BASE;
    RegistryContainer<OspfGlobalInterfaceBaseRegistry> GLOBAL_BASE;
    OptionalAtomicField<uint16_t> PROCESS_ID;
    [[= config::CB{}]] OptionalAtomicField<uint32_t> AREA_ID;
    AtomicField<bool> INCLUDE_SECONDARIES{true};
    ValueField<OspfIPsec> IPSEC;
    OptionalAtomicField<bool> LLS;
    [[= config::CB{}]] AtomicField<bool> PREFIX_SUPPRESSION{false};
    AtomicField<uint16_t> RESYNC_TIMEOUT{5};
    AtomicField<bool> SHUTDOWN{false};
};
}

namespace config
{
/**
 * @brief Per-interface IPv4/IPv6/default OSPF process bindings, indexed by address family.
 * @ingroup OSPF
 */
struct OspfInterfaceAfRegistry : public Registry<OspfInterfaceAfRegistry>
{
    RegistryContainer<OspfGlobalInterfaceRegistry> IPV4;
    RegistryContainer<OspfGlobalInterfaceRegistry> IPV6;
    RegistryContainer<OspfGlobalInterfaceRegistry> DEFAULT;
};
}

namespace config
{
/**
 * @brief OSPF virtual-link configuration fields (reuses the interface base and authentication schemas).
 * @ingroup OSPF
 */
struct OspfVirtualLinkRegistry : public Registry<OspfVirtualLinkRegistry>
{
    using ContextTypes = Contexts<routing::ospf::OspfInterfaceBase>;
    RegistryContainer<OspfGlobalInterfaceBaseRegistry> GLOBAL_BASE;
    RegistryContainer<OspfInterfaceBaseRegistry> BASE;
};
}

#endif // OSPF_INTERFACE_REGISTRY_H
