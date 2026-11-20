/**
 * @file ValueFormat.hpp
 * @brief Turns a stored field value back into the token(s) the grammar reads it from.
 * @ingroup CONFIG_SERIALIZER
 *
 * Parsing this codebase has always been one-way -- @c CliUtils and
 * @c ExecutorUtils turn CLI text into a typed value, and nothing turns a typed
 * value back into text, because nothing needed to until now. This is that
 * other direction, kept to formatting alone: it knows nothing about fields,
 * registries or the command tree, only how to spell one value.
 *
 * Overload on the value's type rather than dispatch through the field kind,
 * so a new scalar type is supported by adding one overload here rather than
 * touching the walker in ConfigSerializer.hpp.
 */

#ifndef CONFIG_SERIALIZER_VALUE_FORMAT_HPP
#define CONFIG_SERIALIZER_VALUE_FORMAT_HPP

#include <cctype>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <Mac.h>
#include "IPAddress.h"
#include "registry/EnumSchema.hpp"
#include "registry/show/Annotations.hpp"
#include "interface/configs/InterfaceType.hpp"

namespace config::serializer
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
 * @brief A bool field is a bare toggle keyword, not "true"/"false"; the caller decides the keyword.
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

/// @brief A string value is written as-is; the grammar never quotes it.
inline std::string formatValue(const std::string& v)
{
    return v;
}

/// @copydoc formatValue(const std::string&)
inline std::string formatValue(std::string_view v)
{
    return std::string(v);
}

/// @brief Dotted-quad text, via IPv4Address::toString().
inline std::string formatValue(const types::IPv4Address& v)
{
    return v.toString();
}

/// @brief Compressed colon-hex text, via IPv6Address::toString().
inline std::string formatValue(const types::IPv6Address& v)
{
    return v.toString();
}

/// @brief Dual-stack address text, formatted by whichever family it holds, via IPAddress::toString().
inline std::string formatValue(const types::IPAddress& v)
{
    return v.toString();
}

/// @brief "address/length" text, via IPv4Prefix::toString().
inline std::string formatValue(const types::IPv4Prefix& v)
{
    return v.toString();
}

/// @brief "address/length" text, via IPv6Prefix::toString().
inline std::string formatValue(const types::IPv6Prefix& v)
{
    return v.toString();
}

/// @brief "address/length" text, formatted by whichever family it holds, via IPPrefix::toString().
inline std::string formatValue(const types::IPPrefix& v)
{
    return v.toString();
}

/// @brief Colon-hex text, via Mac::toString().
inline std::string formatValue(const types::Mac& v)
{
    return v.toString();
}

/// @brief The interface type keyword plus its number, via InterfaceKey::toString().
inline std::string formatValue(const interface::InterfaceKey& v)
{
    return v.toString();
}

/// @brief An address family as the show headers spell it ("IPv4", "IPv6"); its values are sizes, not a 0..COUNT range, so it cannot register as an enum.
inline std::string formatValue(types::AddressFamily v)
{
    switch (v)
    {
    case types::AddressFamily::IPv4: return "IPv4";
    case types::AddressFamily::IPv6: return "IPv6";
    default: return "none";
    }
}

/**
 * @brief The text a show prints for an enum member: its `Label` annotation when one is written, its declared name otherwise.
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
    static constexpr auto texts = std::define_static_array([] {
        std::vector<std::pair<std::underlying_type_t<E>, const char*>> out;
        template for (constexpr std::meta::info m : std::define_static_array(std::meta::enumerators_of(^^E)))
        {
            if constexpr (m == std::meta::enumerators_of(^^E).back() && std::meta::identifier_of(m) == "COUNT")
                continue; // A trailing COUNT names no member.
            std::string_view text = std::meta::identifier_of(m);
            if (const auto labels = std::meta::annotations_of_with_type(m, ^^show::Label); !labels.empty())
                text = std::meta::extract<show::Label>(labels.front()).text;
            out.emplace_back(std::to_underlying([: m :]), std::define_static_string(text));
        }
        return out;
    }());
    for (const auto& [value, text] : texts)
        if (value == std::to_underlying(v)) return std::string(text);
    return {};
}

/**
 * @brief Formats a registered enum's member: its `Label` annotation, or its declared name.
 *
 * With no annotation the text is the enumerator's own spelling, with no case folding: an enum whose members must
 * print lowercase is declared lowercase (`active`, `passive`), so what a reader sees in the declaration is what a
 * show prints. A config enum's CLI keyword does not come from here -- the serializer asks the command tree which word
 * writes the member (see CommandPathIndex::lookupEnumMember) -- so a label never changes what a config line accepts.
 *
 * @param v The enumerator to spell.
 * @return The member's display text.
 */
template <typename E>
requires std::is_enum_v<E> && registry::hasEnumSchemaV<E>
std::string formatValue(E v)
{
    if (std::string text = enumText(v); !text.empty()) return text;
    return std::string(registry::enumMemberName<E>(static_cast<uint16_t>(v)));
}
}

namespace show
{
/// @brief A VRF's name as a show prints it: the default VRF is stored as "" and printed as "default".
inline std::string vrfLabel(const std::string& name)
{
    return name.empty() ? "default" : name;
}
}

#endif // CONFIG_SERIALIZER_VALUE_FORMAT_HPP
