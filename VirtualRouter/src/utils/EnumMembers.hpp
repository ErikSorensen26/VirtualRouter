/**
 * @file EnumMembers.hpp
 * @brief What an enum's declaration says about its members, read by reflection.
 * @ingroup UTILS
 */

#ifndef UTILS_ENUM_MEMBERS_HPP
#define UTILS_ENUM_MEMBERS_HPP

#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

namespace utils
{
/**
 * @brief One past the highest value @p E declares: the slots an array or bitset indexed by @p E needs.
 *
 * The number of members only when the values run from 0 with no gaps; an enum of bit positions or protocol codes
 * answers by its highest value instead. A negative value cannot index anything and is refused.
 *
 * @return The slot count.
 */
template <typename E>
requires std::is_enum_v<E>
consteval std::size_t enumCount()
{
    std::size_t count = 0;
    template for (constexpr std::meta::info member : std::define_static_array(std::meta::enumerators_of(^^E)))
    {
        constexpr auto value = std::to_underlying([: member :]);
        static_assert(static_cast<long long>(value) >= 0, "an enum used as an index cannot declare a negative value");
        if (static_cast<std::size_t>(value) + 1 > count) count = static_cast<std::size_t>(value) + 1;
    }
    return count;
}
}

#endif // UTILS_ENUM_MEMBERS_HPP
