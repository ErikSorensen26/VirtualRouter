/**
 * @file Annotations.hpp
 * @brief The markers a protocol puts on the members and enum values its show reads.
 * @ingroup SHOW
 */

#ifndef SHOW_ANNOTATIONS_HPP
#define SHOW_ANNOTATIONS_HPP

#include <meta>
#include <string_view>

namespace show
{
/**
 * @brief Member marker: this public member of a protocol class is the stat its show reads.
 *
 * Written `[[= show::Statistic{}]]` beside the member, which holds the stat by value. Kept apart from
 * ShowBuilder.hpp so an owner can carry the marker without pulling in the reflection that reads it.
 */
struct Statistic
{
};

/**
 * @brief Enum member marker: the text a show prints for this enumerator, when its symbol is not that text.
 *
 * Written `[[= show::Label{"..."}]]` beside the enumerator. It is display text only: the identifier stays the name a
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

#endif // SHOW_ANNOTATIONS_HPP
