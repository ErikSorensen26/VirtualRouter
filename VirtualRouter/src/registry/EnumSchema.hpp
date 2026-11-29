/**
 * @file EnumSchema.hpp
 * @brief Value enums the grammar can name a member of, and the tables that resolve them.
 * @ingroup CONFIG
 *
 * A config field whose type is an enum is set by naming one of its members, not
 * by typing its numeric value: `area 1 stub` means `AreaType::STUB`. The grammar
 * says which member in an "enum" key, and the flattener has to turn that name
 * into the integer the field stores.
 *
 * That needs the member names as data, and a way back from the enum's own name as
 * it appears in a grammar file. Reflection reads both off the declaration:
 *
 *     enum class Duplex { HALF, FULL, AUTO, COUNT };
 *
 * An enum is registered by ending in a `COUNT` enumerator, the same sentinel
 * EnumBitMap and the serializer already size themselves by; COUNT names no
 * member. An enum without it (a hand-written enum a field stores as a plain
 * value) reports hasEnumSchemaV == false rather than resolving names.
 *
 * Members with explicit values (protocol codes, DSCP points, ...) need nothing
 * extra: `values` holds each member's declared value, which equals its position
 * when none were written, and lookups return the value. Values must fit below
 * ENUM_NOT_FOUND, which the table checks.
 *
 * @see TupleSchema.hpp, which does the same job for tuple member names.
 */

#ifndef ENUM_SCHEMA_HPP
#define ENUM_SCHEMA_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <type_traits>
#include <utility>

#include "utils/TokenHash.hpp"

namespace registry
{
/// @brief Sentinel for an enum or member name that does not resolve.
inline constexpr uint16_t ENUM_NOT_FOUND = 0xFFFFu;

namespace es
{
/// @brief True when @p E is an enum whose last enumerator is named COUNT.
template <typename E>
consteval bool hasCount()
{
    if constexpr (std::is_enum_v<E>)
    {
        const auto all = std::meta::enumerators_of(^^E);
        return !all.empty() && std::meta::identifier_of(all.back()) == "COUNT";
    }
    else
    {
        return false;
    }
}

/// @brief The members of @p E, in declaration order, without the trailing COUNT.
template <typename E>
inline constexpr auto infos = std::define_static_array([] {
    auto all = std::meta::enumerators_of(^^E);
    all.pop_back();
    return all;
}());

template <typename E>
consteval auto buildHashes()
{
    constexpr auto members = infos<E>;
    std::array<uint32_t, members.size()> out{};
    for (std::size_t i = 0; i < members.size(); ++i)
        out[i] = utils::tokenHash(std::meta::identifier_of(members[i]));
    return out;
}

template <typename E>
consteval auto buildNames()
{
    constexpr auto members = infos<E>;
    std::array<std::string_view, members.size()> out{};
    for (std::size_t i = 0; i < members.size(); ++i)
        out[i] = std::string_view(std::define_static_string(std::meta::identifier_of(members[i])));
    return out;
}

template <typename E, std::size_t... Is>
consteval auto buildValues(std::index_sequence<Is...>)
{
    return std::array<uint32_t, sizeof...(Is)>{ static_cast<uint32_t>(std::to_underlying([: infos<E>[Is] :]))... };
}
}

/// @brief True when a type is an enum with a trailing COUNT, which is what registers its member table.
template <typename ENUM>
inline constexpr bool hasEnumSchemaV = es::hasCount<std::remove_cvref_t<ENUM>>();

/// @brief The member table of a registered enum; ill-formed unless hasEnumSchemaV.
template <typename ENUM>
struct EnumTable
{
    static_assert(hasEnumSchemaV<ENUM>, "an enum registers its member names by ending in COUNT");

    using type = ENUM;
    static constexpr std::size_t count = es::infos<ENUM>.size();
    static constexpr std::string_view typeName = std::define_static_string(std::meta::identifier_of(^^ENUM));
    static constexpr uint32_t typeHash = utils::tokenHash(typeName);
    static constexpr std::array<uint32_t, count> members = es::buildHashes<ENUM>();
    static constexpr std::array<std::string_view, count> names = es::buildNames<ENUM>();
    static constexpr std::array<uint32_t, count> values = es::buildValues<ENUM>(std::make_index_sequence<count>{});

    static constexpr bool valuesFit()
    {
        for (uint32_t value : values)
            if (value >= ENUM_NOT_FOUND)
                return false;
        return true;
    }
    static_assert(valuesFit(), "enum member value does not fit below registry::ENUM_NOT_FOUND");
};

/// @brief The generated table for a registered enum; ill-formed unless hasEnumSchemaV.
template <typename ENUM>
using EnumTableOf = EnumTable<std::remove_cvref_t<ENUM>>;

/**
 * @brief Value of a hashed member name within one enum, or ENUM_NOT_FOUND.
 *
 * The value is the member's declared value, which is its position when the enum
 * assigns none, so the flattener can store what it finds here directly.
 */
template <typename ENUM>
constexpr uint16_t findEnumMember(uint32_t nameHash)
{
    if constexpr (hasEnumSchemaV<ENUM>)
    {
        using Table = EnumTableOf<ENUM>;
        for (std::size_t i = 0; i < Table::count; ++i)
            if (Table::members[i] == nameHash)
                return static_cast<uint16_t>(Table::values[i]);
    }
    return ENUM_NOT_FOUND;
}

/**
 * @brief The name of the member with a given value, for diagnostics; empty when none matches.
 *
 * Names are kept beside the hashes only so a grammar naming a member that does
 * not exist can be told what does. Nothing on the resolution path reads them.
 */
template <typename ENUM>
constexpr std::string_view enumMemberName(uint16_t value)
{
    if constexpr (hasEnumSchemaV<ENUM>)
    {
        using Table = EnumTableOf<ENUM>;
        for (std::size_t i = 0; i < Table::count; ++i)
            if (Table::values[i] == value)
                return Table::names[i];
    }
    return {};
}

/// @brief Number of members a registered enum declares; 0 when it has no table.
template <typename ENUM>
constexpr std::size_t enumMemberCount()
{
    if constexpr (hasEnumSchemaV<ENUM>)
        return EnumTableOf<ENUM>::count;
    else
        return 0;
}
}

#endif // ENUM_SCHEMA_HPP
