/**
 * @file ActionFieldResolver.hpp
 * @brief Resolves a runtime (registry, entry[, tuple member]) triple to its real type.
 * @ingroup ACTION
 */

#ifndef ACTION_FIELD_RESOLVER_HPP
#define ACTION_FIELD_RESOLVER_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "registry/action/ActionTable.hpp"
#include "registry/action/ActionTraits.hpp"
#include "registry/action/ActionRegistry.hpp"
#include "registry/TupleSchema.hpp"

#include "ActionIncludes.hpp" // IWYU pragma: keep

namespace action
{
template <typename ENUM>
inline constexpr std::size_t registrySlotsV = static_cast<std::size_t>(ENUM::COUNT);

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

template <typename Fn, typename = void>
struct ActionEntryArgOrVoid { using type = void; };
template <typename Fn>
struct ActionEntryArgOrVoid<Fn, std::void_t<typename ActionEntryArg<Fn>::type>>
{ using type = typename ActionEntryArg<Fn>::type; };

/// @brief Member index within the schema a runtime-named action entry's Arg stores.
template <typename ENUM, std::size_t... Is>
constexpr uint16_t findActionTupleMemberIn(uint16_t entry, uint32_t nameHash, std::index_sequence<Is...>)
{
    uint16_t found = config::TUPLE_NOT_FOUND;
    ([&]{
        if (entry != Is) return;
        using Fn = std::remove_const_t<decltype(ActionRegistryOfT<ENUM>::template EntryAt<static_cast<ENUM>(Is)>)>;
        using Arg = typename ActionEntryArgOrVoid<Fn>::type;
        if constexpr (!std::is_void_v<Arg>)
            if constexpr (config::hasTupleSchemaV<Arg>)
                found = config::findTupleMember<Arg>(nameHash);
    }(), ...);
    return found;
}

/// @brief Resolves @p nameHash against the schema stored by entry @p entry's Arg, within registry @p registry.
template <typename... Ts>
constexpr uint16_t findActionTupleMemberAt(RegistryIdList<Ts...>, uint16_t registry, uint16_t entry,
                                           uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = config::TUPLE_NOT_FOUND;
    ([&]{
        if (i++ != registry) return;
        found = findActionTupleMemberIn<typename Ts::type>(entry, nameHash,
            std::make_index_sequence<registrySlotsV<typename Ts::type>>{});
    }(), ...);
    return found;
}
}

#endif // ACTION_FIELD_RESOLVER_HPP
