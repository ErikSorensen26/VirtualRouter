/**
 * @file ActionTraits.hpp
 * @brief Maps from an action-group enum to the things reflected off its handlers namespace.
 * @ingroup ACTION
 *
 * Mirrors ConfigTraits.hpp: split out because ActionRegistry.hpp needs these
 * and ActionBuilder.hpp includes ActionRegistry.hpp, so declaring them there
 * instead would be a cycle. @ref ActionGroup is left undefined for an enum that
 * declares no registry, so such an enum cannot resolve quietly.
 */

#ifndef ACTION_TRAITS_HPP
#define ACTION_TRAITS_HPP

#include <meta>
#include <type_traits>
#include <cstddef>

namespace action
{
/// @brief A terminal action taking no extra argument.
template <typename T>
using SimpleActionFn = void (*)(T&);

/// @brief What a tag declares about its registry: the context its handlers take and the namespace holding them.
template <typename TAG>
struct ActionGroup;

template <typename ENUM>
struct HashActionRegistry; ///< Maps a group enum to its entry-name hash table.

template <typename ENUM>
struct ActionRegistryOf; ///< Maps a group enum to the ActionRegistry type holding its entries.

template <typename ENUM>
using ActionRegistryOfT = typename ActionRegistryOf<ENUM>::type;

template <typename ENUM, typename = void>
inline constexpr bool hasActionHashesV = false;
template <typename ENUM>
inline constexpr bool hasActionHashesV<ENUM, std::void_t<decltype(HashActionRegistry<ENUM>::hashes)>> = true;

template <typename ENUM, typename = void>
inline constexpr bool hasActionRegistryV = false;
template <typename ENUM>
inline constexpr bool hasActionRegistryV<ENUM, std::void_t<typename ActionRegistryOf<ENUM>::type>> = true;

template <size_t I, auto... Fs> struct ActionEntryAt; ///< Recursive step backing actionEntryAt below.

template <auto F, auto... Fs>
struct ActionEntryAt<0, F, Fs...> { static constexpr auto value = F; }; ///< Base case: I reached 0.

template <size_t I, auto F, auto... Fs>
struct ActionEntryAt<I, F, Fs...> { static constexpr auto value = ActionEntryAt<I - 1, Fs...>::value; }; ///< Recurse, dropping one entry and decrementing I.

/// @brief The I'th handler in a pack of entry function pointers.
template <size_t I, auto... Fs>
inline constexpr auto actionEntryAt = ActionEntryAt<I, Fs...>::value;
}

#endif // ACTION_TRAITS_HPP
