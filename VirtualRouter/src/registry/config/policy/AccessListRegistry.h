/**
 * @file AccessListRegistry.h
 * @brief Standard and extended ACL configuration schemas.
 * @ingroup CONFIG_POLICY
 */

/**
 * @defgroup CONFIG_POLICY Policy Configuration
 * @ingroup CONFIG
 * @brief Configuration schemas for route-maps, access-lists, and prefix-lists.
 */

#ifndef ACCESS_LIST_REGISTRY_HPP
#define ACCESS_LIST_REGISTRY_HPP

#include "types/IPAddress.h"
#include "types/EnumBitMap.hpp"
#include <variant>

#include "registry/config/RegistryContainer.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/schema/TupleSchema.hpp"

namespace config
{
namespace policy::acl
{
/**
 * @brief Specifies how an ACE source or destination is matched.
 * @ingroup CONFIG_POLICY
 */
enum class AclMatchType
{
    PREFIX,       ///< Match against an IP prefix (address + wildcard/mask).
    OBJECT_GROUP, ///< Match against a named object-group.
    PREFIX_LIST   ///< Match against a named prefix-list.
};

/**
 * @brief Port comparison operator for TCP/UDP ACE matching.
 * @ingroup CONFIG_POLICY
 */
enum class Operation { EQ, GT, LT, NEQ };

/**
 * @brief IGMP message type for extended ACE IGMP matching.
 * @ingroup CONFIG_POLICY
 */
enum class Igmp { HQ, HR, PIM };

/**
 * @brief TCP control flag bits used in extended ACE TCP matching.
 * @ingroup CONFIG_POLICY
 */
enum class TcpFlag { ACK, FIN, PSH, RST, SYN, URG };

using MatchIcmp = uint8_t;

using MatchIgmp = std::tuple<
    uint8_t, Igmp
>;

using MatchTcp = std::tuple<
    std::tuple<Operation, std::vector<uint16_t>>,
    std::tuple<Operation, std::vector<uint16_t>>,
    std::tuple<bool, types::EnumBitMap<TcpFlag>, types::EnumBitMap<TcpFlag>>
>;

using MatchUdp = std::tuple<
    std::tuple<Operation, std::vector<uint16_t>>,
    std::tuple<Operation, std::vector<uint16_t>>
>;

using ProtocolMatch = std::variant<
    std::monostate,
    MatchIcmp, MatchIgmp,
    MatchTcp, MatchUdp
>;
}
}

namespace config
{
/**
 * @brief Fields for a single standard ACL entry (permit/deny a source prefix).
 * @ingroup CONFIG_POLICY
 */
struct StandardACERegistry : public Registry<StandardACERegistry>
{
    AtomicField<bool> PERMIT{true};
    ValueField<types::IPv4Prefix> PREFIX;
    AtomicField<bool> LOG{false};
};
}

namespace config
{
/**
 * @brief Fields for a named standard access-list (ordered sequence of StandardACEs).
 * @ingroup CONFIG_POLICY
 */
struct StandardACLRegistry : public Registry<StandardACLRegistry>
{
    OwnedListField<config::StandardACERegistry, uint32_t> SEQUENCE;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] AclEndpointMatch
{
    config::policy::acl::AclMatchType kind{};
    std::variant<types::IPPrefix, std::string> value{};
    bool operator==(const AclEndpointMatch&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] AclTtlMatch
{
    config::policy::acl::Operation op{};
    std::vector<uint8_t> values{};
    bool operator==(const AclTtlMatch&) const = default;
};
}

namespace config
{
/**
 * @brief Fields for a single extended ACL entry (full 5-tuple + option matching).
 * @ingroup CONFIG_POLICY
 */
struct ExtendedACERegistry : public Registry<ExtendedACERegistry>
{
    AtomicField<uint8_t> PROTOCOL{0};
    OptionalAtomicField<uint16_t> TIMEOUT;
    AtomicField<bool> REFLECT{false};
    AtomicField<bool> AUTH_ACTIVATED{false};
    ValueField<AclEndpointMatch> SRC;
    ValueField<AclEndpointMatch> DST;
    OptionalAtomicField<uint8_t> DSCP;
    AtomicField<bool> LOG{false};
    AtomicField<bool> LOG_INPUT{false};
    OptionalAtomicField<uint8_t> IP_OPTION;
    OptionalAtomicField<uint8_t> PRECEDENCE;
    ValueField<std::string> TIME_RANGE;
    OptionalAtomicField<uint8_t> TOS;
    ValueField<AclTtlMatch> TTL;
    ValueField<policy::acl::ProtocolMatch> PROTOCOL_MATCH;
};
}

namespace config
{
/**
 * @brief Fields for a named extended access-list (ordered sequence of ExtendedACEs).
 * @ingroup CONFIG_POLICY
 */
struct ExtendedACLRegistry : public Registry<ExtendedACLRegistry>
{
    OwnedListField<config::ExtendedACERegistry, uint32_t> SEQUENCES;
};
}

#endif // ACCESS_LIST_REGISTRY_HPP
