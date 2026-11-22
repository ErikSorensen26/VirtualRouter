/**
 * @file ValueText.hpp
 * @brief Turns a value into its text, and measures that text without making it.
 * @ingroup UTILS
 *
 * A type joins by marking itself with the annotations in TextAnnotations.hpp, so nothing here names the types it
 * formats. Where a value has a formatLength(), it must agree with its formatValue(); change the two together.
 */

#ifndef UTILS_VALUE_TEXT_HPP
#define UTILS_VALUE_TEXT_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "utils/text/TextAnnotations.hpp"

namespace utils
{
/// @brief Formats a plain integer as decimal text.
template <typename T>
requires std::is_integral_v<T> && (!std::is_same_v<T, bool>)
std::string formatValue(T v)
{
    if constexpr (std::is_same_v<T, uint8_t> || std::is_same_v<T, int8_t>)
        return std::to_string(static_cast<int>(v));
    else
        return std::to_string(v);
}

/**
 * @brief A bool has no text of its own; the caller decides what it prints as (a keyword, or "true"/"false").
 *
 * Constrained to an exact @c bool argument rather than a plain @c formatValue(bool)
 * overload: a non-template overload is a candidate for anything implicitly
 * convertible to bool, which includes any type with a one-step conversion to
 * an integral (IPv6Address's `operator __uint128_t()`, for one) and made an
 * otherwise-unambiguous call to a real overload ambiguous against this one.
 * An exact-match constraint only competes for a literal bool.
 */
template <typename T>
requires std::is_same_v<T, bool>
std::string formatValue(T) = delete;

/// @brief A string value is written as-is, unquoted.
inline std::string formatValue(const std::string& v)
{
    return v;
}

/// @copydoc formatValue(const std::string&)
inline std::string formatValue(std::string_view v)
{
    return std::string(v);
}

/// @brief A self-formatted value's own text.
template <SelfFormatted T>
std::string formatValue(const T& v)
{
    return v.[:toStringOf<T>:]();
}

/// @brief A wrapper that converts to a self-formatted value; no template sees through the conversion.
template <typename W>
concept WrapsSelfFormatted = requires { typename W::type; } && SelfFormatted<typename W::type> &&
    std::is_convertible_v<const W&, const typename W::type&>;

/// @brief A wrapper prints as the value it wraps.
template <WrapsSelfFormatted W>
std::string formatValue(const W& wrapped)
{
    return formatValue(static_cast<const typename W::type&>(wrapped));
}

/// @brief Any enum can be spelled: its declaration already names every member.
template <typename E>
concept FormattableEnum = std::is_enum_v<E>;

/// @brief One enumerator's display text and the facts about it a width or a truth test needs, all known at compile time.
template <typename E>
struct EnumLabel
{
    std::underlying_type_t<E> value;
    const char* text;
    uint32_t length;
    bool multiline; ///< The text holds a newline, so it cannot be measured as one line.
};

/// @brief The display text of every member of @p E, from the declaration (its `Label`, else its name).
template <typename E>
requires std::is_enum_v<E>
const auto& enumLabels()
{
    static constexpr auto texts = std::define_static_array([] {
        std::vector<EnumLabel<E>> out;
        template for (constexpr std::meta::info m : std::define_static_array(std::meta::enumerators_of(^^E)))
        {
            std::string_view text = std::meta::identifier_of(m);
            if (const auto labels = std::meta::annotations_of_with_type(m, ^^Label); !labels.empty())
                text = std::meta::extract<Label>(labels.front()).text;
            out.push_back(EnumLabel<E>{std::to_underlying([: m :]), std::define_static_string(text),
                                       static_cast<uint32_t>(text.size()), text.find('\n') != std::string_view::npos});
        }
        return out;
    }());
    return texts;
}

/**
 * @brief An enum member's text: its `Label` annotation when one is written, its declared name otherwise.
 *
 * Built from the declaration itself, so a renamed or added member can never leave a separate table behind.
 *
 * @param v The enumerator to spell.
 * @return The member's display text; empty when @p E declares no member with @p v's value.
 */
template <typename E>
requires std::is_enum_v<E>
std::string enumText(E v)
{
    for (const EnumLabel<E>& e : enumLabels<E>())
        if (e.value == std::to_underlying(v)) return std::string(e.text);
    return {};
}

/**
 * @brief Formats an enum's member: its `Label` annotation, or its declared name.
 *
 * With no annotation the text is the enumerator's own spelling, with no case folding: an enum whose members must
 * print lowercase is declared lowercase (`active`, `passive`), so what a reader sees in the declaration is what
 * prints. This is not how a config line spells an enum: the serializer asks the command tree which word writes the
 * member, so a label never changes what a config line accepts.
 *
 * @param v The enumerator to spell.
 * @return The member's display text; empty for a value @p E does not declare.
 */
template <FormattableEnum E>
std::string formatValue(E v)
{
    return enumText(v);
}

/**
 * @brief The exact size of a value's formatted text, without making the text.
 *
 * The companion of formatValue(): a type's formatLength()
 * answers the width of what its formatValue() spells. @c multiline is set when the text holds a line break, which a cell cannot be measured as a single line
 * with; a value whose text is not known this way has no overload and is spelled instead.
 */
struct TextSize
{
    size_t length = 0;      ///< Characters the formatted text holds.
    bool multiline = false; ///< The text holds a line break.
};

/// @brief Decimal digits of @p v, without a division loop: a bit-length estimate corrected by one compare.
constexpr size_t decimalDigits(uint64_t v) noexcept
{
    static constexpr uint64_t POW10[20] = {1ull, 10ull, 100ull, 1000ull, 10000ull, 100000ull, 1000000ull, 10000000ull,
                                           100000000ull, 1000000000ull, 10000000000ull, 100000000000ull, 1000000000000ull,
                                           10000000000000ull, 100000000000000ull, 1000000000000000ull, 10000000000000000ull,
                                           100000000000000000ull, 1000000000000000000ull, 10000000000000000000ull};
    const uint64_t w = v | 1;
    const size_t estimate = ((64u - static_cast<unsigned>(std::countl_zero(w))) * 1233u) >> 12;
    return estimate + 1 - (w < POW10[estimate]);
}

/// @brief Plain decimal text, with a sign for a negative.
template <typename T>
requires std::is_integral_v<T> && (!std::is_same_v<T, bool>)
[[gnu::always_inline]] inline TextSize formatLength(T v) noexcept
{
    if constexpr (std::is_signed_v<T>)
    {
        const uint64_t magnitude = v < 0 ? static_cast<uint64_t>(-(v + 1)) + 1 : static_cast<uint64_t>(v);
        return {decimalDigits(magnitude) + (v < 0 ? 1 : 0), false};
    }
    else return {decimalDigits(static_cast<uint64_t>(v)), false};
}

/// @brief A string's own size; multiline when it holds a line break.
[[gnu::always_inline]] inline TextSize formatLength(std::string_view v) noexcept
{
    return {v.size(), v.find('\n') != std::string_view::npos};
}

/// @brief A self-formatted value's own length.
template <SelfFormatted T>
[[gnu::always_inline]] inline TextSize formatLength(const T& v) noexcept
{
    return {v.[:sizeOf<T>:](), false};
}

/// @brief An enum's member lengths indexed by value, so a width is one load; @c allInRange is false if a member is not 0..255.
template <typename E>
struct EnumLengthTable
{
    std::array<uint32_t, 256> code{}; ///< length | multiline << 31; 0 when no member has that value.
    bool allInRange = true;
};

template <typename E>
const EnumLengthTable<E>& enumLengthTable()
{
    static const auto table = []
    {
        EnumLengthTable<E> out{};
        for (const EnumLabel<E>& e : enumLabels<E>())
        {
            if (e.value < 0 || static_cast<std::make_unsigned_t<std::underlying_type_t<E>>>(e.value) >= out.code.size())
            {
                out.allInRange = false;
                continue;
            }
            out.code[static_cast<size_t>(e.value)] = e.length | (e.multiline ? 0x80000000u : 0u);
        }
        return out;
    }();
    return table;
}

/// @brief The length of an enum's text, from the same declaration the spelling reads.
template <FormattableEnum E>
[[gnu::always_inline]] inline TextSize formatLength(E v) noexcept
{
    const auto under = std::to_underlying(v);
    const auto& dense = enumLengthTable<E>();
    if (dense.allInRange && under >= 0 && static_cast<std::make_unsigned_t<std::underlying_type_t<E>>>(under) < dense.code.size())
    {
        const uint32_t code = dense.code[static_cast<size_t>(under)];
        return {code & 0x7FFFFFFFu, (code & 0x80000000u) != 0};
    }
    else
    {
        for (const EnumLabel<E>& e : enumLabels<E>())
            if (e.value == under) return {e.length, e.multiline};
    }
    return {}; // an undeclared value has no text
}
}

#endif // UTILS_VALUE_TEXT_HPP
