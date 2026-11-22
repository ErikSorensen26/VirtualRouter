/**
 * @file TextAnnotations.hpp
 * @brief The markers that say how a type or an enum member turns into text.
 * @ingroup UTILS
 */

#ifndef UTILS_TEXT_ANNOTATIONS_HPP
#define UTILS_TEXT_ANNOTATIONS_HPP

#include <meta>
#include <string_view>
#include <type_traits>

namespace utils
{
/**
 * @brief Member function marker: spells a value of this type. A type that formats itself marks this and its @ref Size.
 *
 * The text is one line that is never empty, "false" or a number, so a format's `if=` always reads it as true.
 */
struct ToString
{
};

/// @brief Member function marker: answers the length of the @ref ToString text without making it.
struct Size
{
};

/// @brief The member function of @p T that carries @p Marker; a null reflection when none does.
template <typename T, typename Marker>
consteval std::meta::info findMarked()
{
    for (std::meta::info m : std::meta::members_of(^^T, std::meta::access_context::unchecked()))
        if (std::meta::is_function(m) && !std::meta::annotations_of_with_type(m, ^^Marker).empty()) return m;
    return {};
}

template <typename T>
inline constexpr std::meta::info toStringOf = findMarked<T, ToString>();

template <typename T>
inline constexpr std::meta::info sizeOf = findMarked<T, Size>();

/// @brief A type that formats itself: it marks both a @ref ToString and a @ref Size function.
template <typename T>
concept SelfFormatted = std::is_class_v<T> && requires { sizeof(T); } &&
    (toStringOf<T> != std::meta::info{}) && (sizeOf<T> != std::meta::info{});

/**
 * @brief Enum member marker: the text a show prints for this enumerator, when its symbol is not that text.
 *
 * Written `[[= utils::Label{"..."}]]` beside the enumerator. It is display text only: the identifier stays the name a
 * grammar names the member by and the name diagnostics list, so a label can spell what no identifier could without
 * making the member unnameable.
 */
struct Label
{
    const char* text; ///< Static storage holding the label; a structural type cannot hold a string_view or point at a string literal.

    /// @brief Copies @p s into static storage so the annotation can be read back at compile time.
    consteval Label(std::string_view s) : text(std::define_static_string(s)) {}
};
}

#endif // UTILS_TEXT_ANNOTATIONS_HPP
