/**
 * @file OspfInterfaceRegistry.h
 * @brief OSPF interface-specific configuration registry.
 * @ingroup OSPF
 *
 * Defines per-interface OSPF parameters including area assignment,
 * router timers (hello, dead), cost metric, network type, authentication,
 * priority (for DR election), and interface options.
 */

#ifndef OSPF_INTERFACE_REGISTRY_H
#define OSPF_INTERFACE_REGISTRY_H

#include <optional>

#include "registry/config/ConfigTypes.hpp"
#include "IPAddress.h"
#include "registry/config/ConfigBuilder.hpp"
#include "registry/EnumSchema.hpp"
#include "registry/TupleSchema.hpp"

#include "registry/FieldAccessor.hpp" // IWYU pragma: keep

#define OSPF_NETWORK_TYPE(X) \
    X(BROADCAST) \
    X(NON_BROADCAST) \
    X(POINT_TO_MULTIPOINT) \
    X(POINT_TO_MULTIPOINT_BROADCAST) \
    X(POINT_TO_POINT)

DEFINE_CONFIG_ENUM(OspfNetworkType, OSPF_NETWORK_TYPE);
#undef OSPF_NETWORK_TYPE

#define OSPF_AUTH_TYPE(X) \
    X(NULL_AUTH, 0) \
    X(SIMPLE, 1) \
    X(CRYPTO, 2)

DEFINE_CONFIG_VALUE_ENUM(OspfAuthType, OSPF_AUTH_TYPE, uint8_t);
#undef OSPF_AUTH_TYPE

#define OSPF_IPSEC_AUTH_TYPE(X) \
    X(NULL_AUTH) \
    X(MD5) \
    X(SHA1)

DEFINE_REGISTRY_ENUM(config::ospf, IPsecAuthType, OSPF_IPSEC_AUTH_TYPE);
#undef OSPF_IPSEC_AUTH_TYPE

#define OSPF_IPSEC_ENCRYPT_TYPE(X) \
    X(NULL_TYPE) \
    X(_3DES) \
    X(AES_CBC_128) \
    X(AES_CBC_192) \
    X(AES_CBC_256) \
    X(DES)

DEFINE_REGISTRY_ENUM(config::ospf, IPsecEncryptType, OSPF_IPSEC_ENCRYPT_TYPE);
#undef OSPF_IPSEC_ENCRYPT_TYPE

#define OSPF_INTERFACE_BASE_FIELD_LIST(X, Y) \
    OPTIONAL_ATOMIC_FIELD_CB(X, Y, DEAD_INTERVAL, uint16_t) \
    OPTIONAL_ATOMIC_FIELD_CB(X, Y, HELLO_INTERVAL, uint16_t) \
    OPTIONAL_ATOMIC_FIELD_CB(X, Y, HELLO_MULTIPLIER, uint8_t) \
    ATOMIC_FIELD(X, Y, RETRANSMIT_INTERVAL, uint16_t, 5) \
    ATOMIC_FIELD(X, Y, TRANSMIT_DELAY, uint16_t, 1) \
    OPTIONAL_ATOMIC_FIELD(X, Y, TTL_SEC, bool) TODO \
    ATOMIC_FIELD(X, Y, TTL_SEC_HOPS, uint8_t, 1) TODO

DEFINE_CONFIG_REGISTRY(OspfInterfaceBase, OSPF_INTERFACE_BASE_FIELD_LIST);
#undef OSPF_INTERFACE_BASE_FIELD_LIST

#define OSPF_NEIGHBOR_FIELDS(X) \
    X(types::IPAddress,               address) \
    X(IGNOR(std::optional<uint16_t>), cost) \
    X(IGNOR(bool),                    databaseFilter) \
    X(IGNOR(std::optional<uint16_t>), pollInterval) \
    X(IGNOR(std::optional<uint8_t>),  priority)

DEFINE_CONFIG_TUPLE_SCHEMA(OspfNeighbor, OSPF_NEIGHBOR_FIELDS);
#undef OSPF_NEIGHBOR_FIELDS

/**
 * @brief Per-interface OSPF configuration fields (cost, network type, DR priority, neighbors).
 * @ingroup OSPF
 */
#define OSPF_INTERFACE_FIELD_LIST(X, Y) \
    REGISTRY_CONTAINER(X, Y, BASE, OspfInterfaceBaseRegistry) \
    ATOMIC_FIELD(X, Y, BFD, bool, false) TODO \
    OPTIONAL_ATOMIC_FIELD(X, Y, COST, uint16_t) \
    ATOMIC_FIELD(X, Y, DATABASE_FILTER, bool, false) \
    ATOMIC_FIELD_CB(X, Y, DEMAND_CIRCUIT, bool, false) \
    ATOMIC_FIELD_CB(X, Y, DEMAND_CIRCUIT_IGNORE, bool, false) \
    ATOMIC_FIELD_CB(X, Y, FLOOD_REDUCTION, bool, false) \
    ATOMIC_FIELD(X, Y, GRACEFUL_RESTART_HELPER, bool, true) \
    ATOMIC_FIELD(X, Y, MTU_IGNORE, bool, false) \
    LIST_FIELD_CB(X, Y, NEIGHBOR, OspfNeighbor) \
    ATOMIC_FIELD_CB(X, Y, NETWORK, OspfNetworkType, OspfNetworkType::BROADCAST) \
    ATOMIC_FIELD(X, Y, PRIORITY, uint8_t, 1) \
    ATOMIC_FIELD_CB(X, Y, PASSIVE, bool, false)

DEFINE_CONFIG_REGISTRY(OspfInterface, OSPF_INTERFACE_FIELD_LIST);
#undef OSPF_INTERFACE_FIELD_LIST

/**
 * @brief Groups the address-family-agnostic base interface config with its IPv4 and IPv6 variants.
 * @ingroup OSPF
 */
#define OSPF_INTERFACE_ADDRESS_FAMILY(X, Y) \
    REGISTRY_CONTAINER(X, Y, BASE, OspfInterfaceRegistry) \
    REGISTRY_CONTAINER(X, Y, IPV4, OspfInterfaceRegistry) \
    REGISTRY_CONTAINER(X, Y, IPV6, OspfInterfaceRegistry)

DEFINE_CONFIG_REGISTRY(OspfInterfaceAddressFamily, OSPF_INTERFACE_ADDRESS_FAMILY)
#undef OSPF_INTERFACE_ADDRESS_FAMILY

/**
 * @brief IPsec (SPI, auth/encryption type and keys) fields for an OSPFv3 interface or virtual link.
 *
 * A tuple rather than a sub-registry: every member is one command line's
 * worth of trailing clauses (`spi <N> esp <enc-type> <enc-key> <auth-type>
 * <auth-key>`), typed in a fixed order the grammar alone decides -- exactly
 * TupleStaging.hpp's model (stage each member as its own token is parsed,
 * commit once), not ConfigRegistry's independent, declaration-order-visited
 * fields. See writeTupleLine's doc for why a sub-registry's own field-order
 * serialization (emitChainedScalar) cannot reconstruct a line whose typed
 * order differs from field-declaration order, which this schema's own typed
 * order does (spi, esp <enc-type> <enc-key>, then <auth-type> <auth-key>).
 * @ingroup OSPF
 */
#define OSPF_IPSEC_FIELDS(X) \
    X(std::optional<uint32_t>, spi) \
    X(ospf::IPsecEncryptType,  encryptionType) \
    X(std::string,             encryptionKey) \
    X(ospf::IPsecAuthType,     authenticationType) \
    X(std::string,             authenticationKey)

DEFINE_CONFIG_TUPLE_SCHEMA(OspfIPsec, OSPF_IPSEC_FIELDS);
#undef OSPF_IPSEC_FIELDS

#define OSPF_MESSAGE_DIGEST_KEY(X) \
    X(uint8_t,            keyId) \
    X(IGNOR(std::string), digest)

DEFINE_CONFIG_TUPLE_SCHEMA(OspfMessageDigestKey, OSPF_MESSAGE_DIGEST_KEY);
#undef OSPF_MESSAGE_DIGEST_KEY

/**
 * @brief OSPFv2-style authentication fields (key, message-digest keys) for a global interface config.
 * @ingroup OSPF
 */
#define OSPF_GLOBAL_INTERFACE_BASE_FIELD_LIST(X, Y) \
    ATOMIC_FIELD(X, Y, INSTANCE_ID, uint8_t, 0) \
    OPTIONAL_ATOMIC_FIELD(X, Y, AUTHENTICATION_TYPE, OspfAuthType) \
    OPTIONAL_ATOMIC_FIELD(X, Y, AUTHENTICATION_KEY, uint64_t) \
    LIST_FIELD_CB(X, Y, MESSAGE_DIGEST_KEYS, OspfMessageDigestKey) \
    ATOMIC_FIELD(X, Y, MESSAGE_DIGEST_ENCRYPT, bool, false)

DEFINE_CONFIG_REGISTRY(OspfGlobalInterfaceBase, OSPF_GLOBAL_INTERFACE_BASE_FIELD_LIST);
#undef OSPF_GLOBAL_INTERFACE_BASE_FIELD_LIST

/**
 * @brief Per-interface OSPF process binding: area/process assignment, IPsec, and per-process config.
 * @ingroup OSPF
 */
#define OSPF_GLOBAL_INTERFACE_FIELD_LIST(X, Y) \
    REGISTRY_CONTAINER(X, Y, BASE, OspfInterfaceRegistry) \
    REGISTRY_CONTAINER(X, Y, GLOBAL_BASE, OspfGlobalInterfaceBaseRegistry) \
    OWNED_LIST_FIELD(X, Y, PROCESS_CONFIGS, OspfInterfaceAddressFamilyRegistry, uint32_t) \
    OPTIONAL_ATOMIC_FIELD(X, Y, PROCESS_ID, uint16_t) \
    OPTIONAL_ATOMIC_FIELD(X, Y, AREA_ID, uint32_t) \
    ATOMIC_FIELD(X, Y, INCLUDE_SECONDARIES, bool, true) \
    VALUE_FIELD(X, Y, IPSEC, OspfIPsec) \
    OPTIONAL_ATOMIC_FIELD(X, Y, LLS, bool) \
    ATOMIC_FIELD_CB(X, Y, PREFIX_SUPPRESSION, bool, false) \
    ATOMIC_FIELD(X, Y, RESYNC_TIMEOUT, uint16_t, 5) TODO \
    ATOMIC_FIELD(X, Y, SHUTDOWN, bool, false) TODO

DEFINE_CONFIG_REGISTRY(OspfGlobalInterface, OSPF_GLOBAL_INTERFACE_FIELD_LIST);
#undef OSPF_GLOBAL_INTERFACE_FIELD_LIST

/**
 * @brief Per-interface IPv4/IPv6/default OSPF process bindings, indexed by address family.
 * @ingroup OSPF
 */
#define OSPF_INTERFACE_AF_FIELD_LIST(X, Y) \
    REGISTRY_CONTAINER(X, Y, IPV4, OspfGlobalInterfaceRegistry) \
    REGISTRY_CONTAINER(X, Y, IPV6, OspfGlobalInterfaceRegistry) \
    REGISTRY_CONTAINER(X, Y, DEFAULT, OspfGlobalInterfaceRegistry)

DEFINE_CONFIG_REGISTRY(OspfInterfaceAf, OSPF_INTERFACE_AF_FIELD_LIST);
#undef OSPF_INTERFACE_AF_FIELD_LIST

/**
 * @brief OSPF virtual-link configuration fields (reuses the interface base and authentication schemas).
 * @ingroup OSPF
 */
#define OSPF_VIRTUAL_LINK_FIELD_LIST(X, Y) \
    REGISTRY_CONTAINER(X, Y, GLOBAL_BASE, OspfGlobalInterfaceBaseRegistry) \
    REGISTRY_CONTAINER(X, Y, BASE, OspfInterfaceBaseRegistry)

DEFINE_CONFIG_REGISTRY(OspfVirtualLink, OSPF_VIRTUAL_LINK_FIELD_LIST);
#undef OSPF_VIRTUAL_LINK_FIELD_LIST

#endif // OSPF_INTERFACE_REGISTRY_H
