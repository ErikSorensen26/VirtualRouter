/**
 * @file PropVisit.hpp
 * @brief Walks the reflected props of a stat, for the binding and the row readers.
 * @ingroup SHOW
 */

#ifndef SHOW_PROP_VISIT_HPP
#define SHOW_PROP_VISIT_HPP

#include <cstddef>
#include <cstdint>
#include <utility>

#include "registry/show/data/Stat.hpp"
#include "registry/show/data/StatReflection.hpp"

namespace show::binding
{
/// @brief Calls @p f with the index of every prop of @p T, none skipped; true when any call returned true.
template <typename T, typename F>
constexpr bool forEachProp(F&& f)
{
    return [&]<std::size_t... Is>(std::index_sequence<Is...>) {
        bool any = false;
        ((any = f(std::integral_constant<std::size_t, Is>{}) || any), ...);
        return any;
    }(std::make_index_sequence<refl::propCount<T>()>{});
}

/// @brief True when stat @p T declares a prop named by @p tok of its own, ignoring what its lists yield.
template <typename T>
constexpr bool declares(uint32_t tok)
{
    return forEachProp<T>([tok](auto index) { return refl::propHash<T, decltype(index)::value> == tok; });
}

/// @brief The stat behind one entry of a list: a borrowed reference, a borrowed pointer, or a value an external prop returned.
template <typename Kid>
decltype(auto) kidStat(Kid& kid)
{
    if constexpr (IsStatRef<std::remove_cvref_t<Kid>>) return kid.get();
    else if constexpr (requires { *kid; }) return *kid;
    else return (kid);
}
}

#endif // SHOW_PROP_VISIT_HPP
