/**
 * @file RegistryIdList.hpp
 * @brief The type list the config and action registry ids are built from, and the lookups over it.
 * @ingroup CONFIG
 */

#ifndef REGISTRY_ID_LIST_HPP
#define REGISTRY_ID_LIST_HPP

#include <cstddef>
#include <cstdint>
#include <type_traits>

// An id list macro emits ", Entry" per row; this drops the first comma.
#define REGISTRY_TAIL(first, ...) __VA_ARGS__
#define REGISTRY_STRIP_LEADING_COMMA(...) REGISTRY_TAIL(__VA_ARGS__)

namespace schema
{
/// @brief One registry's type paired with the hash of its name; one row of an id list.
template <typename T, uint32_t H>
struct RegistryIdEntry
{
    using type = T;
    static constexpr uint32_t hash = H;
};

/// @brief A type list of RegistryIdEntry, whose order fixes every registry id.
template <typename... Ts>
struct RegistryIdList {};

/// @brief Sentinel for a name that does not resolve in an id list.
inline constexpr uint16_t LIST_NOT_FOUND = 0xFFFFu;

/// @brief Number of registries in the list.
template <typename... Ts>
constexpr std::size_t listSize(RegistryIdList<Ts...>) { return sizeof...(Ts); }

/// @brief A registry's id is its position in the list; the list's size for a type that is not in it.
template <typename T, typename... Ts>
constexpr uint16_t indexOf(RegistryIdList<Ts...>)
{
    uint16_t i = 0;
    uint16_t found = static_cast<uint16_t>(sizeof...(Ts));
    ((std::is_same_v<T, typename Ts::type> ? found = i : i++), ...);
    return found;
}

/// @brief Registry id for a hashed registry name, or LIST_NOT_FOUND.
template <typename... Ts>
constexpr uint16_t findRegistry(RegistryIdList<Ts...>, uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = LIST_NOT_FOUND;
    ((Ts::hash == nameHash ? found = i : i++), ...);
    return found;
}
}

#endif // REGISTRY_ID_LIST_HPP
