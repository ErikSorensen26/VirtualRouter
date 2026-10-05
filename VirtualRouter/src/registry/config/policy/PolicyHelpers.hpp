/**
 * @file PolicyHelpers.hpp
 * @brief Shared policy types used by more than one routing protocol registry.
 * @ingroup CONFIG_POLICY
 *
 * Declares the `PolicyDistributeListType` config enum and the `PolicyDistributeList` tuple
 * schema. These live here rather than in a protocol registry because the
 * `distribute_list` grammar definition is shared across EIGRP, OSPF and BGP.
 */

#ifndef POLICY_HELPERS_HPP
#define POLICY_HELPERS_HPP

#include <optional>

#include "registry/EnumSchema.hpp"
#include "registry/TupleSchema.hpp"
#include "interface/configs/InterfaceType.hpp"

#define DISTRIBUTE_LIST_TYPES(X) \
    X(ACL) \
    X(GATEWAY) \
    X(PREFIX) \
    X(PREFIX_GATEWAY) \
    X(ROUTE_MAP)

DEFINE_CONFIG_ENUM(PolicyDistributeListType, DISTRIBUTE_LIST_TYPES);
#undef DISTRIBUTE_LIST_TYPES

#define DISTRIBUTE_LIST_FIELDS(X) \
    X(PolicyDistributeListType, distribution) \
    X(std::optional<::interface::InterfaceKey>, interface) \
    X(std::string, filterList) \
    X(std::string, prefixList)

DEFINE_CONFIG_TUPLE_SCHEMA(PolicyDistributeList, DISTRIBUTE_LIST_FIELDS);
#undef DISTRIBUTE_LIST_FIELDS

#define TABLE_MAP_FIELDS(X) \
    X(std::string, list) \
    X(bool, filter)

DEFINE_CONFIG_TUPLE_SCHEMA(PolicyTableMap, TABLE_MAP_FIELDS);
#undef TABLE_MAP_FIELDS

#endif // POLICY_HELPERS_HPP
