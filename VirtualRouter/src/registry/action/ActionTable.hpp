/**
 * @file ActionTable.hpp
 * @brief The registry id list and lookups over it that need no concrete registry type.
 * @ingroup ACTION
 */

#ifndef ACTION_TABLE_HPP
#define ACTION_TABLE_HPP

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "registry/action/ActionBuilder.hpp"

#define ACTION_REGISTRY_LIST(X) \
    X(PrivExec) \

namespace action
{
/// @brief One registry's enum type paired with the hash of its name; one row of @ref RegistryEntries.
template <typename T, uint32_t H>
struct RegistryIdEntry
{
    using type = T;
    static constexpr uint32_t hash = H;
};

/// @brief A type list of RegistryIdEntry, whose order fixes every registry id.
template <typename... Ts>
struct RegistryIdList {};

#define ACTION_FORWARD_DECLARE(X) enum class X;
ACTION_REGISTRY_LIST(ACTION_FORWARD_DECLARE)

// Leading comma, stripped by ACTION_STRIP_LEADING_COMMA.
#define ACTION_ID_ENTRY(ENUM) \
    , RegistryIdEntry<ENUM, utils::tokenHash(#ENUM)>

using RegistryEntries = RegistryIdList<
    ACTION_STRIP_LEADING_COMMA(ACTION_REGISTRY_LIST(ACTION_ID_ENTRY))
>;

/// @brief Sentinel for a name that does not resolve to a registry, entry, or member.
inline constexpr uint16_t ACTION_NOT_FOUND = 0xFFFFu;

/// @brief Number of registries in the list; also the RegistryEntry row count.
template <typename... Ts>
constexpr std::size_t listSize(RegistryIdList<Ts...>) { return sizeof...(Ts); }

/// @brief A registry's id is its position in the list; a type not in the list is a compile error.
template <typename ENUM, typename... Ts>
constexpr uint16_t indexOf(RegistryIdList<Ts...>)
{
    uint16_t i = 0;
    uint16_t found = static_cast<uint16_t>(sizeof...(Ts));
    ((std::is_same_v<ENUM, typename Ts::type> ? found = i : i++), ...);
    return found;
}

/// @brief Action-registry id for a hashed registry name, or ACTION_NOT_FOUND.
template <typename... Ts>
constexpr uint16_t findRegistry(RegistryIdList<Ts...>, uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = ACTION_NOT_FOUND;
    ((Ts::hash == nameHash ? found = i : i++), ...);
    return found;
}
}

#endif // ACTION_TABLE_HPP
