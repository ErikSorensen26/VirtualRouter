/**
 * @file TupleSchema.hpp
 * @brief Named members over a plain struct, and the tables that resolve those names.
 * @ingroup CONFIG
 */

#ifndef TUPLE_SCHEMA_HPP
#define TUPLE_SCHEMA_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include "utils/TokenHash.hpp"

namespace config
{
/// @brief Sentinel for a tuple member name that does not resolve.
inline constexpr uint16_t TUPLE_NOT_FOUND = 0xFFFFu;

/// @brief Annotation marking a struct as a tuple schema: `struct [[= config::TupleSchema{}]] Name { ... };`.
struct TupleSchema {};

/// @brief Annotation marking a tuple schema as resolvable by the grammar's two-part "Schema::member" spelling.
struct AmbiguousTuple {};

namespace ts
{
/// @brief True when @p T is a class carrying the TupleSchema annotation.
template <typename T>
consteval bool isSchema()
{
    if constexpr (std::is_class_v<T>)
        return !std::meta::annotations_of_with_type(^^T, ^^TupleSchema).empty();
    else
        return false;
}

/// @brief True when @p T is an AmbiguousTuple-annotated class.
template <typename T>
consteval bool isAmbiguous()
{
    if constexpr (std::is_class_v<T>)
        return !std::meta::annotations_of_with_type(^^T, ^^AmbiguousTuple).empty();
    else
        return false;
}

/// @brief The data members of @p T in declaration order, in storage that outlives constant evaluation.
template <typename T>
inline constexpr auto memberInfos = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));

/// @brief The name hash of every member of @p T, by position.
template <typename T>
consteval auto buildHashes()
{
    constexpr auto infos = memberInfos<T>;
    std::array<uint32_t, infos.size()> out{};
    for (std::size_t i = 0; i < infos.size(); ++i)
        out[i] = utils::tokenHash(std::meta::identifier_of(infos[i]));
    return out;
}

/// @brief The name of every member of @p T, by position, copied into static storage.
template <typename T>
consteval auto buildNames()
{
    constexpr auto infos = memberInfos<T>;
    std::array<std::string_view, infos.size()> out{};
    for (std::size_t i = 0; i < infos.size(); ++i)
        out[i] = std::string_view(std::define_static_string(std::meta::identifier_of(infos[i])));
    return out;
}

template <std::size_t Count, std::size_t TableSize>
constexpr std::array<uint16_t, TableSize> buildMemberTable(const std::array<uint32_t, Count>& hashes)
{
    std::array<uint16_t, TableSize> table{};
    for (auto& slot : table)
        slot = TUPLE_NOT_FOUND;
    constexpr std::size_t mask = TableSize - 1;
    for (std::size_t i = 0; i < Count; ++i)
    {
        std::size_t slot = hashes[i] & mask;
        while (table[slot] != TUPLE_NOT_FOUND)
            slot = (slot + 1) & mask;
        table[slot] = static_cast<uint16_t>(i);
    }
    return table;
}

template <typename T>
struct IsStdTuple : std::false_type {};
template <typename... Ts>
struct IsStdTuple<std::tuple<Ts...>> : std::true_type {};
}

/// @brief True when a type is an annotated tuple schema, as opposed to a bare std::tuple or any other class.
template <typename T>
inline constexpr bool hasTupleSchemaV = ts::isSchema<std::remove_cvref_t<T>>();

/// @brief True when a type is a bare std::tuple.
template <typename T>
inline constexpr bool isStdTupleV = ts::IsStdTuple<std::remove_cvref_t<T>>::value;

/**
 * @brief The tables describing one tuple schema; ill-formed unless hasTupleSchemaV.
 *
 * What the old macro emitted as static members of the schema itself. The name
 * and hash arrays are parallel to the struct's members, and the open-addressed
 * probe table maps a name hash back to its position.
 */
template <typename T>
struct TupleInfo
{
    static_assert(hasTupleSchemaV<T>, "TupleInfo needs a struct marked [[= config::TupleSchema{}]]");

    static constexpr std::size_t count = ts::memberInfos<T>.size();
    static constexpr std::string_view typeName = std::define_static_string(std::meta::identifier_of(^^T));
    static constexpr uint32_t typeHash = utils::tokenHash(typeName);
    static constexpr bool ambiguousEligible = ts::isAmbiguous<T>();
    static constexpr std::array<uint32_t, count> members = ts::buildHashes<T>();
    static constexpr std::array<std::string_view, count> names = ts::buildNames<T>();
    static constexpr std::size_t TableSize = std::bit_ceil(count * 2);
    static constexpr std::array<uint16_t, TableSize> memberTable =
        ts::buildMemberTable<count, TableSize>(members);
};

/// @brief The index of the member of tuple schema @p T whose name hashes to @p nameHash (open-addressed lookup), or TUPLE_NOT_FOUND.
template <typename T>
constexpr uint16_t findTupleMember(uint32_t nameHash)
{
    if constexpr (hasTupleSchemaV<T>)
    {
        using Info = TupleInfo<std::remove_cvref_t<T>>;
        constexpr std::size_t mask = Info::TableSize - 1;
        std::size_t slot = nameHash & mask;
        for (std::size_t probes = 0; probes < Info::TableSize; ++probes)
        {
            const uint16_t idx = Info::memberTable[slot];
            if (idx == TUPLE_NOT_FOUND)
                return TUPLE_NOT_FOUND;
            if (Info::members[idx] == nameHash)
                return idx;
            slot = (slot + 1) & mask;
        }
    }
    return TUPLE_NOT_FOUND;
}

/// @brief The name of member @p index of schema @p T; empty when @p T has no schema or the index is out of range.
template <typename T>
constexpr std::string_view tupleMemberName(uint16_t index)
{
    if constexpr (hasTupleSchemaV<T>)
    {
        using Info = TupleInfo<std::remove_cvref_t<T>>;
        if (index < Info::count)
            return Info::names[index];
    }
    return {};
}

/// @brief Number of named members of schema @p T; 0 when @p T has no schema.
template <typename T>
constexpr std::size_t tupleMemberCount()
{
    if constexpr (hasTupleSchemaV<T>)
        return TupleInfo<std::remove_cvref_t<T>>::count;
    else
        return 0;
}

/// @brief The result of resolving a tuple member by name: the schema's type name, whether its hash matched, and the member index (set only on a match).
struct TupleResolution
{
    uint16_t index = TUPLE_NOT_FOUND;
    bool typeMatched = false;
    std::string_view typeName;
};

/// @brief Resolves a "Type::member" name against one known schema type, checking the type name as well as the member.
template <typename T>
constexpr TupleResolution resolveTupleSchema(uint32_t typeHash, uint32_t memberHash)
{
    TupleResolution out;
    if constexpr (hasTupleSchemaV<T>)
    {
        using Info = TupleInfo<std::remove_cvref_t<T>>;
        out.typeName = Info::typeName;
        out.typeMatched = (Info::typeHash == typeHash);
        if (out.typeMatched)
            out.index = findTupleMember<T>(memberHash);
    }
    return out;
}

/**
 * @brief Positional access to a tuple schema or a bare std::tuple, alike.
 *
 * Generic staging, comparison and printing code walks a value member by member
 * and cannot name `std::get` once a schema is a struct, so it asks here. The
 * schema branch splices the reflected member at that position.
 */
namespace tup
{
/// @brief Number of members of a schema or std::tuple; 0 for anything else.
template <typename T>
inline constexpr std::size_t sizeV = [] {
    using U = std::remove_cvref_t<T>;
    if constexpr (isStdTupleV<U>)
        return std::tuple_size_v<U>;
    else if constexpr (hasTupleSchemaV<U>)
        return TupleInfo<U>::count;
    else
        return std::size_t{0};
}();

template <typename T, std::size_t I>
struct Element;

template <typename T, std::size_t I>
requires isStdTupleV<T>
struct Element<T, I>
{
    using type = std::tuple_element_t<I, std::remove_cvref_t<T>>;
};

template <typename T, std::size_t I>
requires hasTupleSchemaV<T>
struct Element<T, I>
{
    using type = typename [: std::meta::type_of(ts::memberInfos<std::remove_cvref_t<T>>[I]) :];
};

/// @brief The type of member @p I of a schema or std::tuple.
template <typename T, std::size_t I>
using ElementAt = typename Element<T, I>::type;

/// @brief Member @p I of a schema or std::tuple, as a reference of the argument's value category.
template <std::size_t I, typename T>
constexpr decltype(auto) get(T&& value)
{
    using U = std::remove_cvref_t<T>;
    if constexpr (isStdTupleV<U>)
        return std::get<I>(std::forward<T>(value));
    else
        return (std::forward<T>(value).[: ts::memberInfos<U>[I] :]);
}
}
}

#endif // TUPLE_SCHEMA_HPP
