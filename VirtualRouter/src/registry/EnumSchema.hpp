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
 * That needs two things a plain `enum class` cannot give it -- the member names
 * as data, and a way back from the enum's own name as it appears in a grammar
 * file. DEFINE_CONFIG_ENUM emits both from one member list:
 *
 *     #define DUPLEX_MEMBERS(X) X(HALF) X(FULL) X(AUTO)
 *     DEFINE_CONFIG_ENUM(Duplex, DUPLEX_MEMBERS);
 *
 * yields `enum class Duplex { HALF, FULL, AUTO, COUNT }` alongside a
 * `DuplexEnumTable` carrying the type-name hash and one member-name hash per
 * value. A member's value is its position, so the hash table is parallel to the
 * enum and the index the flattener stores *is* the value the field receives.
 *
 * The tables are found through EnumSchema<ENUM>, which the macro specializes in
 * namespace registry right after the enum, so defining an enum also registers it.
 *
 * DEFINE_CONFIG_VALUE_ENUM is the variant for enums whose members carry explicit
 * values (protocol codes, DSCP points, ...). Its table adds a `values` array, and
 * lookups return the value rather than the position. Values must fit below
 * ENUM_NOT_FOUND, which the macro checks.
 *
 * @see TupleSchema.hpp, which does the same job for tuple member names.
 */

#ifndef ENUM_SCHEMA_HPP
#define ENUM_SCHEMA_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "utils/TokenHash.hpp"

namespace registry
{
/**
 * @brief Maps a registry value enum to its generated member table.
 *
 * Left undefined for anything enum did not name, so a field
 * whose type is a hand written enum reports hasEnumSchemaV == false rather than
 * resolving names against a table that does not exist.
 */
template <typename ENUM>
struct EnumSchema;

/// @brief True when a type is an enum with a registered member table.
template <typename ENUM, typename = void>
inline constexpr bool hasEnumSchemaV = false;

template <typename ENUM>
inline constexpr bool hasEnumSchemaV<ENUM, std::void_t<decltype(EnumSchema<ENUM>::table::members)>> = true;

/// @brief Sentinel for an enum or member name that does not resolve.
inline constexpr uint16_t ENUM_NOT_FOUND = 0xFFFFu;

/// @brief The generated table for a registered enum; ill-formed unless hasEnumSchemaV.
template <typename ENUM>
using EnumTableOf = typename EnumSchema<ENUM>::table;

/// @brief True when a registered enum carries explicit member values (DEFINE_*_VALUE_ENUM).
template <typename ENUM, typename = void>
inline constexpr bool hasEnumValuesV = false;

template <typename ENUM>
inline constexpr bool hasEnumValuesV<ENUM, std::void_t<decltype(EnumSchema<ENUM>::table::values)>> = true;

/**
 * @brief Value of a hashed member name within one enum, or ENUM_NOT_FOUND.
 *
 * For a plain enum the value is the member's position: DEFINE_REGISTRY_ENUM
 * assigns no explicit values, so position and value are the same number and the
 * flattener can store what it finds here directly. A value enum returns the
 * member's declared value.
 */
template <typename ENUM>
constexpr uint16_t findEnumMember(uint32_t nameHash)
{
    if constexpr (hasEnumSchemaV<ENUM>)
    {
        using Table = EnumTableOf<ENUM>;
        for (std::size_t i = 0; i < Table::count; ++i)
            if (Table::members[i] == nameHash)
            {
                if constexpr (hasEnumValuesV<ENUM>)
                    return static_cast<uint16_t>(Table::values[i]);
                else
                    return static_cast<uint16_t>(i);
            }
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
        if constexpr (hasEnumValuesV<ENUM>)
        {
            for (std::size_t i = 0; i < Table::count; ++i)
                if (Table::values[i] == value)
                    return Table::names[i];
        }
        else if (value < Table::count)
        {
            return Table::names[value];
        }
    }
    return {};
}

/// @brief True when every value in a value enum's table fits below ENUM_NOT_FOUND.
template <typename Table>
constexpr bool enumValuesFit()
{
    for (uint32_t value : Table::values)
        if (value >= ENUM_NOT_FOUND)
            return false;
    return true;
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

#define REGISTRY_ENUM_M(NAME) NAME,
#define REGISTRY_VALUE_ENUM_M(NAME, VALUE) NAME = VALUE,

#define REGISTRY_ENUM_M_HASH(NAME) utils::tokenHash(#NAME),
#define REGISTRY_VALUE_ENUM_M_HASH(NAME, VALUE) utils::tokenHash(#NAME),

#define REGISTRY_ENUM_M_NAME(NAME) std::string_view(#NAME),
#define REGISTRY_VALUE_ENUM_M_NAME(NAME, VALUE) std::string_view(#NAME),

#define REGISTRY_VALUE_ENUM_M_VALUE(NAME, VALUE) static_cast<uint32_t>(VALUE),

#define DEFINE_REGISTRY_ENUM(NS, NAME, MEMBER_LIST)                                       \
    namespace NS                                                                          \
    {                                                                                     \
    enum class NAME { MEMBER_LIST(REGISTRY_ENUM_M) COUNT };                               \
    struct NAME##EnumTable                                                                \
    {                                                                                     \
        using type = NAME;                                                                \
        static constexpr uint32_t typeHash = utils::tokenHash(#NAME);                  \
        static constexpr std::string_view typeName = std::string_view(#NAME);             \
        static constexpr std::size_t count = static_cast<std::size_t>(NAME::COUNT);       \
        static constexpr std::array members = { MEMBER_LIST(REGISTRY_ENUM_M_HASH) };      \
        static constexpr std::array names = { MEMBER_LIST(REGISTRY_ENUM_M_NAME) };        \
    };                                                                                    \
    }                                                                                     \
    namespace registry                                                                    \
    { template <> struct EnumSchema<NS::NAME> { using table = NS::NAME##EnumTable; }; }   \
    static_assert(registry::hasEnumSchemaV<NS::NAME>, "enum registration did not take effect")

#define DEFINE_REGISTRY_VALUE_ENUM(NS, NAME, MEMBER_LIST, TYPE)                           \
    namespace NS                                                                          \
    {                                                                                     \
    enum class NAME : TYPE { MEMBER_LIST(REGISTRY_VALUE_ENUM_M) COUNT };                  \
    struct NAME##EnumTable                                                                \
    {                                                                                     \
        using type = NAME;                                                                \
        static constexpr uint32_t typeHash = utils::tokenHash(#NAME);                  \
        static constexpr std::string_view typeName = std::string_view(#NAME);             \
        static constexpr std::array members = { MEMBER_LIST(REGISTRY_VALUE_ENUM_M_HASH) };\
        static constexpr std::array names = { MEMBER_LIST(REGISTRY_VALUE_ENUM_M_NAME) };  \
        static constexpr std::array values = { MEMBER_LIST(REGISTRY_VALUE_ENUM_M_VALUE) };\
        static constexpr std::size_t count = members.size();                              \
    };                                                                                    \
    }                                                                                     \
    namespace registry                                                                    \
    { template <> struct EnumSchema<NS::NAME> { using table = NS::NAME##EnumTable; }; }   \
    static_assert(registry::enumValuesFit<NS::NAME##EnumTable>(),                         \
                  "value enum member does not fit below registry::ENUM_NOT_FOUND");       \
    static_assert(registry::hasEnumSchemaV<NS::NAME>, "enum registration did not take effect")

#define DEFINE_CONFIG_ENUM(NAME, MEMBER_LIST) DEFINE_REGISTRY_ENUM(config, NAME, MEMBER_LIST)
#define DEFINE_ACTION_ENUM(NAME, MEMBER_LIST) DEFINE_REGISTRY_ENUM(action, NAME, MEMBER_LIST)

#define DEFINE_CONFIG_VALUE_ENUM(NAME, MEMBER_LIST, TYPE) DEFINE_REGISTRY_VALUE_ENUM(config, NAME, MEMBER_LIST, TYPE)
#define DEFINE_ACTION_VALUE_ENUM(NAME, MEMBER_LIST, TYPE) DEFINE_REGISTRY_VALUE_ENUM(action, NAME, MEMBER_LIST, TYPE)

#endif // ENUM_SCHEMA_HPP
