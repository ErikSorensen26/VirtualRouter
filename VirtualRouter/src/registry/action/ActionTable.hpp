/**
 * @file ActionTable.hpp
 * @brief The canonical set of action registries, and what is derived from it.
 * @ingroup ACTION
 *
 * Mirrors ConfigTable.hpp's CONFIG_ID_LIST, minus the flat cross-registry
 * slot table: nothing packs an action id the way configId packs a
 * registry+field pair, since an action is resolved and run in one step
 * (@ref action::ActionRegistry::dispatch / rescope), not addressed into a
 * shared table.
 */

#ifndef ACTION_TABLE_HPP
#define ACTION_TABLE_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "registry/action/ActionBuilder.hpp"
#include "registry/action/ActionTraits.hpp"

#include "ActionIncludes.hpp" // IWYU pragma: keep

#define ACTION_REGISTRY_LIST(X) \
    X(PrivExec)

namespace action
{
template <typename T, uint32_t H>
struct RegistryIdEntry
{
    using type = T;
    static constexpr uint32_t hash = H;
};

template <typename... Ts>
struct RegistryIdList {};

// Leading comma, stripped by ACTION_STRIP_LEADING_COMMA.
#define ACTION_ID_ENTRY(ENUM) \
    , RegistryIdEntry<ENUM, utils::tokenHash(#ENUM)>

using RegistryEntries = RegistryIdList<
    ACTION_STRIP_LEADING_COMMA(ACTION_REGISTRY_LIST(ACTION_ID_ENTRY))
>;

inline constexpr uint16_t ACTION_NOT_FOUND = 0xFFFFu;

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

template <typename ENUM>
inline constexpr std::size_t registrySlotsV = static_cast<std::size_t>(ENUM::COUNT);

/// @brief Action-registry id for a hashed registry name, or ACTION_NOT_FOUND.
template <typename... Ts>
constexpr uint16_t findRegistry(RegistryIdList<Ts...>, uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = ACTION_NOT_FOUND;
    ((Ts::hash == nameHash ? found = i : i++), ...);
    return found;
}

/// @brief Entry index for a hashed name within one registry, or ACTION_NOT_FOUND.
template <typename ENUM>
constexpr uint16_t findAction(uint32_t nameHash)
{
    if constexpr (hasActionHashesV<ENUM>)
    {
        auto& hashes = HashActionRegistry<ENUM>::hashes;
        for (std::size_t i = 0; i < registrySlotsV<ENUM>; ++i)
            if (hashes[i] == nameHash)
                return static_cast<uint16_t>(i);
    }
    return ACTION_NOT_FOUND;
}

/**
 * @brief Resolves an action hash against a registry known only at runtime.
 *
 * The generator has an id parsed from the grammar, not a type, so this walks
 * the list to recover the type and then searches that registry's hashes; see
 * @ref config::findFieldIn, which this mirrors.
 */
template <typename... Ts>
constexpr uint16_t findActionIn(RegistryIdList<Ts...>, uint16_t registry, uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = ACTION_NOT_FOUND;
    ([&]{ if (i++ == registry) found = findAction<typename Ts::type>(nameHash); }(), ...);
    return found;
}

/// @brief The show format an entry renders, in a registry known only at runtime; empty for one that is not a show.
template <typename... Ts>
constexpr std::string_view actionShowFormatIn(RegistryIdList<Ts...>, uint16_t registry, uint16_t entry)
{
    uint16_t i = 0;
    std::string_view format;
    ([&]{
        if (i++ != registry || entry >= registrySlotsV<typename Ts::type>) return;
        format = showFormat(static_cast<typename Ts::type>(entry));
    }(), ...);
    return format;
}
}

#endif // ACTION_TABLE_HPP
