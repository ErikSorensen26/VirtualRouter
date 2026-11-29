/**
 * @file TypeTraits.hpp
 * @brief Small type traits shared across subsystems.
 * @ingroup UTILS
 */

#ifndef UTILS_TYPE_TRAITS_HPP
#define UTILS_TYPE_TRAITS_HPP

#include <optional>
#include <type_traits>

namespace utils
{
/// @brief True when T is a std::optional.
template <typename T>
struct IsOptional : std::false_type {};

template <typename T>
struct IsOptional<std::optional<T>> : std::true_type {};
}

#endif // UTILS_TYPE_TRAITS_HPP
