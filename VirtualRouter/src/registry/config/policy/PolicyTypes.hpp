/**
 * @file PolicyTypes.hpp
 * @brief Shared policy types used by more than one routing protocol registry.
 * @ingroup CONFIG_POLICY
 */

#ifndef POLICY_HELPERS_HPP
#define POLICY_HELPERS_HPP

#include <optional>

#include "registry/schema/EnumSchema.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "interface/configs/InterfaceType.hpp"

namespace config
{
enum class PolicyDistributeListType { ACL, GATEWAY, PREFIX, PREFIX_GATEWAY, ROUTE_MAP };
}

namespace config
{
struct [[= schema::TupleSchema{}, = schema::AmbiguousTuple{}]] PolicyDistributeList
{
    PolicyDistributeListType distribution{};
    std::optional<::interface::InterfaceKey> interface{};
    std::string filterList{};
    std::string prefixList{};
    bool operator==(const PolicyDistributeList&) const = default;
};
}

namespace config
{
struct [[= schema::TupleSchema{}]] PolicyTableMap
{
    std::string list{};
    bool filter{};
    bool operator==(const PolicyTableMap&) const = default;
};
}

#endif // POLICY_HELPERS_HPP
