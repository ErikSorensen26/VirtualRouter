/**
 * @file ActionTable.hpp
 * @brief The canonical set of action groups, and what is derived from it.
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
#include <type_traits>
#include "registry/action/ActionTraits.hpp"

namespace action
{
template <typename T, uint32_t H>
struct ActionGroupIdEntry
{
    using type = T;
    static constexpr uint32_t hash = H;
};

template <typename... Ts>
struct ActionGroupIdList {};

// Leading comma, stripped by ACTION_STRIP_LEADING_COMMA.
#define ACTION_GROUP_ID_ENTRY(ENUM) \
    , ActionGroupIdEntry<ENUM, registry::tokenHash(#ENUM)>

inline constexpr uint16_t ACTION_NOT_FOUND = 0xFFFFu;

template <typename... Ts>
constexpr std::size_t actionGroupListSize(ActionGroupIdList<Ts...>) { return sizeof...(Ts); }

/// @brief A group's id is its position in the list; a type not in the list is a compile error.
template <typename ENUM, typename... Ts>
constexpr uint16_t actionGroupIndexOf(ActionGroupIdList<Ts...>)
{
    uint16_t i = 0;
    uint16_t found = static_cast<uint16_t>(sizeof...(Ts));
    ((std::is_same_v<ENUM, typename Ts::type> ? found = i : i++), ...);
    return found;
}

template <typename ENUM>
inline constexpr std::size_t actionEntryCountV = static_cast<std::size_t>(ENUM::COUNT);

/// @brief Action-group id for a hashed group name, or ACTION_NOT_FOUND.
template <typename... Ts>
constexpr uint16_t findActionGroup(ActionGroupIdList<Ts...>, uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = ACTION_NOT_FOUND;
    ((Ts::hash == nameHash ? found = i : i++), ...);
    return found;
}

/// @brief Entry index for a hashed name within one group, or ACTION_NOT_FOUND.
template <typename ENUM>
constexpr uint16_t findAction(uint32_t nameHash)
{
    if constexpr (hasActionHashesV<ENUM>)
    {
        auto& hashes = ActionHashRegistry<ENUM>::hashes;
        for (std::size_t i = 0; i < actionEntryCountV<ENUM>; ++i)
            if (hashes[i] == nameHash)
                return static_cast<uint16_t>(i);
    }
    return ACTION_NOT_FOUND;
}
}

#endif // ACTION_TABLE_HPP
