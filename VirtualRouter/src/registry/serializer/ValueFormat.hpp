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
#include <string>
#include <string_view>
#include <type_traits>

#include <Mac.h>
#include "IPAddress.h"
#include "registry/EnumSchema.hpp"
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

/**
 * @brief Formats a config enum's member name, e.g. `AreaType::STUB` -> "stub".
 *
 * The grammar spells enum members as the lowercase keyword it matched, and the
 * table @ref registry::EnumTable reflects stores names exactly as written in the
 * member-list macro (upper case, by this codebase's convention) -- so this
 * lowercases what the table returns rather than assuming the table already
 * has CLI casing, which would silently drift if that convention ever changed.
 */
template <typename E>
requires std::is_enum_v<E> && registry::hasEnumSchemaV<E>
std::string formatValue(E v)
{
    std::string_view name = registry::enumMemberName<E>(static_cast<uint16_t>(v));
    std::string out(name);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
}

#endif // CONFIG_SERIALIZER_VALUE_FORMAT_HPP
