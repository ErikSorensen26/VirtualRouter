/**
 * @file ActionIds.hpp
 * @brief The registry id list and lookups over it that need no concrete registry type.
 * @ingroup ACTION
 */

#ifndef ACTION_TABLE_HPP
#define ACTION_TABLE_HPP

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "registry/action/ActionBuilder.hpp"
#include "registry/schema/RegistryIdList.hpp"

#define ACTION_REGISTRY_LIST(X) \
    X(PrivExec) \

namespace action
{
using schema::RegistryIdEntry;
using schema::RegistryIdList;
using schema::listSize;
using schema::indexOf;
using schema::findRegistry;

#define ACTION_FORWARD_DECLARE(X) enum class X;
ACTION_REGISTRY_LIST(ACTION_FORWARD_DECLARE)

// Leading comma, stripped by REGISTRY_STRIP_LEADING_COMMA.
#define ACTION_ID_ENTRY(ENUM) \
    , RegistryIdEntry<ENUM, utils::tokenHash(#ENUM)>

using RegistryEntries = RegistryIdList<
    REGISTRY_STRIP_LEADING_COMMA(ACTION_REGISTRY_LIST(ACTION_ID_ENTRY))
>;

/// @brief Sentinel for a name that does not resolve to a registry, entry, or member.
inline constexpr uint16_t ACTION_NOT_FOUND = schema::LIST_NOT_FOUND;
}

#endif // ACTION_TABLE_HPP
