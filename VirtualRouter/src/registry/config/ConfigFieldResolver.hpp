/**
 * @file ConfigFieldResolver.hpp
 * @brief Resolves a runtime (registry, field[, tuple member]) triple to its real type.
 * @ingroup CONFIG
 */

#ifndef CONFIG_FIELD_RESOLVER_HPP
#define CONFIG_FIELD_RESOLVER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

#include "types/EnumBitMap.hpp"

#include "registry/schema/EnumSchema.hpp"
#include "registry/config/ConfigTraits.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "registry/config/RegistryIds.hpp"

#include "registry/config/ConfigIncludes.hpp" // IWYU pragma: keep

namespace config
{
/**
 * @brief Slots a registry occupies in the slot table: one per declared field.
 *
 * PrefixList is the exception -- its registry is templated over the prefix
 * family, so its slot count is the fixed field list it declares for each.
 */
template <typename RegistryT>
inline constexpr std::size_t registrySlotsV = refl::fieldCount<RegistryT>();

template <>
inline constexpr std::size_t registrySlotsV<PrefixListSlot> = PrefixListSlot::slots;

/**
 * @brief True when a registry has a field-name hash table.
 *
 * Reflection derives one for every registry struct. PrefixList, a template with one
 * instantiation per prefix family, has none, so its fields
 * cannot be named from the grammar. It still takes an id and reserves slots, it
 * just resolves nothing.
 */
template <typename ENUM, typename = void>
inline constexpr bool hasHashesV = false;

template <typename ENUM>
inline constexpr bool hasHashesV<ENUM, std::void_t<decltype(HashConfigRegistry<ENUM>::hashes)>> = true;

/**
 * @brief Field index for a hashed field name within one registry, or NOT_FOUND.
 *
 * HashConfigRegistry's table is parallel to the field list.
 *
 * @param nameHash Hash of the field name.
 * @return The field index, or NOT_FOUND.
 */
template <typename ENUM>
constexpr uint16_t findField(uint32_t nameHash)
{
    if constexpr (hasHashesV<ENUM>)
    {
        auto& hashes = HashConfigRegistry<ENUM>::hashes;
        for (std::size_t i = 0; i < registrySlotsV<ENUM>; ++i)
            if (hashes[i] == nameHash)
                return static_cast<uint16_t>(i);
    }
    return NOT_FOUND;
}

/**
 * @brief Resolves a field hash against a registry known only at runtime.
 *
 * The generator has an id parsed from the grammar, not a type, so this walks the
 * list to recover the type and then searches that registry's hashes.
 *
 * @param registry Registry id.
 * @param nameHash Hash of the field name.
 * @return The field index, or NOT_FOUND.
 */
template <typename... Ts>
constexpr uint16_t findFieldIn(RegistryIdList<Ts...>, uint16_t registry, uint32_t nameHash)
{
    uint16_t i = 0;
    uint16_t found = NOT_FOUND;
    ([&]{ if (i++ == registry) found = findField<typename Ts::type>(nameHash); }(), ...);
    return found;
}

/**
 * @brief Calls f.template operator()<FieldT>() for a field named at runtime.
 *
 * Every lookup below starts the same way: the grammar supplies a registry id and
 * a field index, and the answer needs the field's type. Recovering it means two
 * expansions -- one over the registry list, one over that registry's fields --
 * which is the bulk of what each lookup would otherwise repeat. It is written
 * once here so each of them is only the question it actually asks.
 *
 * @param field Field index within the registry.
 * @param f Callable invoked with the field type.
 */
template <typename RegistryT, typename F, std::size_t... Is>
constexpr void visitFieldIn(uint16_t field, F&& f, std::index_sequence<Is...>)
{
    if constexpr (hasFieldsV<RegistryT>)
        ([&]{
            if (field == Is)
                f.template operator()<typename RegistryT::template FieldTypeAt<Is>>();
        }(), ...);
}

/// @brief Finds the registry @p registry names in the list, then calls visitFieldIn() for @p field within it.
template <typename... Ts, typename F>
constexpr void visitField(RegistryIdList<Ts...>, uint16_t registry, uint16_t field, F&& f)
{
    uint16_t i = 0;
    ([&]{
        if (i++ == registry)
            visitFieldIn<typename Ts::type>(field, f,
                std::make_index_sequence<registrySlotsV<typename Ts::type>>{});
    }(), ...);
}

/**
 * @brief The tuple schema a field stores; the field itself when it stores none.
 *
 * ListField names its per-entry type `element`, since it also builds
 * `std::vector<element>` from it; every other field kind names the same thing
 * `type`. @ref rt::hasElementV is checked first so a ListField (which has both) resolves
 * to the schema rather than the vector.
 */
namespace rt
{
template <typename FieldT, typename = void>
inline constexpr bool hasElementV = false;
template <typename FieldT>
inline constexpr bool hasElementV<FieldT, std::void_t<typename FieldT::element>> = true;

// Every real field kind has `type`; ListField also has `element`, its
// per-entry type, which must win since `type` there is std::vector<element>.
template <typename FieldT, typename = void>
struct Schema { using type = FieldT; };

template <typename FieldT>
struct Schema<FieldT, std::enable_if_t<hasElementV<FieldT>>> { using type = typename FieldT::element; };

template <typename FieldT>
struct Schema<FieldT, std::enable_if_t<!hasElementV<FieldT>, std::void_t<typename FieldT::type>>>
{ using type = typename FieldT::type; };
}

template <typename FieldT>
using SchemaOf = typename rt::Schema<FieldT>::type;

template <typename FieldT>
inline constexpr bool fieldHasSchemaV = schema::hasTupleSchemaV<SchemaOf<FieldT>>;

/// @brief True when a field stores a tuple schema that opted into the "Schema::member" short form.
template <typename FieldT, typename = void>
inline constexpr bool fieldHasAmbiguousSchemaV = false;

template <typename FieldT>
inline constexpr bool fieldHasAmbiguousSchemaV<FieldT, std::enable_if_t<fieldHasSchemaV<FieldT>>> =
    schema::TupleInfo<SchemaOf<FieldT>>::ambiguousEligible;

/**
 * @brief Where a "Schema::member" spelling's schema is stored, and how uniquely.
 *
 * Fields storing the same schema name their members alike, so a member resolves
 * the same way through any of them. What differs is which field is written, so
 * when count > 1 the field is left for the caller to resolve.
 */
struct TupleFieldLookup
{
    uint16_t registry = NOT_FOUND; ///< Registry of the first field storing the schema.
    uint16_t field = NOT_FOUND;    ///< The first field storing the schema.
    uint16_t count = 0;            ///< Fields storing the schema; >1 leaves the field to the caller.
};

/// @brief Counts the fields of one registry storing a named ambiguous-eligible schema, into out.
template <typename RegistryT, std::size_t... Is>
constexpr void countSchemaIn(TupleFieldLookup& out, uint16_t registry, uint32_t typeHash,
                             std::index_sequence<Is...>)
{
    if constexpr (hasFieldsV<RegistryT>)
        ([&]{
            using FieldT = typename RegistryT::template FieldTypeAt<Is>;
            if constexpr (fieldHasAmbiguousSchemaV<FieldT>)
                if (schema::TupleInfo<SchemaOf<FieldT>>::typeHash == typeHash)
                {
                    if (out.count == 0) { out.registry = registry; out.field = static_cast<uint16_t>(Is); }
                    ++out.count;
                }
        }(), ...);
}

/**
 * @brief Finds the field storing a named, ambiguous-eligible tuple schema.
 *
 * The two-part "Schema::member" spelling names no field, so the field is what
 * has to be recovered. A field declares the schema itself rather than its Tuple
 * precisely so this is answerable: Tuple is structural and two schemas sharing a
 * shape would be indistinguishable through it. Only schemas declared with
 * schema::AmbiguousTuple match here -- a plain schema's name is
 * never mistaken for a grammar reference, so a typo'd "Registry::field" always
 * reports as an unknown registry instead of silently resolving as one.
 *
 * Every match is counted rather than the first returned, because a schema stored
 * by more than one field makes the short form ambiguous and the caller reports
 * that instead of picking one.
 *
 * @param typeHash Hash of the schema name.
 * @return The matching field and how many fields matched.
 */
template <typename... Ts>
constexpr TupleFieldLookup findTupleField(RegistryIdList<Ts...>, uint32_t typeHash)
{
    TupleFieldLookup out;

    uint16_t reg = 0;
    (countSchemaIn<typename Ts::type>(out, reg++, typeHash,
        std::make_index_sequence<registrySlotsV<typename Ts::type>>{}), ...);

    return out;
}

/// @brief Calls @p f(registry, field) for every field of one registry storing a named ambiguous-eligible schema.
template <typename RegistryT, typename F, std::size_t... Is>
constexpr void forEachSchemaFieldIn(uint16_t registry, uint32_t typeHash, F&& f,
                                    std::index_sequence<Is...>)
{
    if constexpr (hasFieldsV<RegistryT>)
        ([&]{
            using FieldT = typename RegistryT::template FieldTypeAt<Is>;
            if constexpr (fieldHasAmbiguousSchemaV<FieldT>)
                if (schema::TupleInfo<SchemaOf<FieldT>>::typeHash == typeHash)
                    f(registry, static_cast<uint16_t>(Is));
        }(), ...);
}

/**
 * @brief Calls @p f(registry, field) for every field, across every registry,
 * storing a named ambiguous-eligible tuple schema.
 *
 * The enumerating counterpart of @ref findTupleField: where that answers "is
 * this schema ambiguous", this visits every field an ambiguous grammar node
 * could have meant -- needed to index such a node under all of them, since
 * which one applies is not decided until execution (see
 * CommandNode::hasAmbiguousTuple()).
 *
 * @param typeHash Hash of the schema name.
 * @param f Callable given each matching registry and field.
 */
template <typename... Ts, typename F>
constexpr void forEachTupleField(RegistryIdList<Ts...>, uint32_t typeHash, F&& f)
{
    uint16_t reg = 0;
    (forEachSchemaFieldIn<typename Ts::type>(reg++, typeHash, f,
        std::make_index_sequence<registrySlotsV<typename Ts::type>>{}), ...);
}

/// @brief Member index within the schema a runtime-named field stores.
template <typename... Ts>
constexpr uint16_t findTupleMemberAt(RegistryIdList<Ts...> list, uint16_t registry,
                                     uint16_t field, uint32_t nameHash)
{
    uint16_t found = schema::TUPLE_NOT_FOUND;
    visitField(list, registry, field, [&]<typename FieldT>{
        if constexpr (fieldHasSchemaV<FieldT>)
            found = schema::findTupleMember<SchemaOf<FieldT>>(nameHash);
    });
    return found;
}

/**
 * @brief The tuple schema hash a field stores, or 0 when it stores none.
 *
 * Lets a schema named ambiguously at grammar-compile time (see bindTupleSchema)
 * be matched, at execution time, against whichever concrete field a sibling
 * command on the same line actually resolved to: same hash means same schema,
 * so the ambiguous write's member index applies to that field's tuple.
 *
 * @param list The registry id list.
 * @param registry Registry id.
 * @param field Field index.
 * @return The schema hash, or 0.
 */
template <typename... Ts>
constexpr uint32_t tupleSchemaHashAt(RegistryIdList<Ts...> list, uint16_t registry, uint16_t field)
{
    uint32_t hash = 0;
    visitField(list, registry, field, [&]<typename FieldT>{
        if constexpr (fieldHasSchemaV<FieldT>)
            hash = schema::TupleInfo<SchemaOf<FieldT>>::typeHash;
    });
    return hash;
}

/**
 * @brief What a grammar's "Type::MEMBER" resolved to against one field.
 *
 * Separated from a bare index because the two ways it can fail need telling
 * apart: naming the wrong enum entirely is a different grammar mistake from
 * naming a member the right enum does not have.
 */
struct EnumResolution
{
    uint16_t index = schema::ENUM_NOT_FOUND;   ///< The member's value, when it resolved.
    bool     fieldIsEnum = false;      ///< The type has a member table.
    bool     typeMatched = false;      ///< The named type is that type.
    bool     isBitMap = false;         ///< The field stores a set of members, not one.
    std::string_view fieldTypeName;    ///< For the diagnostic when it is not.
};

/**
 * @brief Resolves "Type::MEMBER" against one known field type.
 *
 * A bitmap field is named by the enum it is indexed by rather than by its
 * storage integer, so the enum is what the member is resolved against and the
 * caller is told to set a bit instead of writing the value.
 *
 * @param typeHash Hash of the enum's name.
 * @param memberHash Hash of the member's name.
 * @return The resolution result.
 */
template <typename T>
constexpr EnumResolution resolveEnumOn(uint32_t typeHash, uint32_t memberHash)
{
    using Value = typename types::EnumBitMapEnumOr<T>::type;

    EnumResolution out;
    if constexpr (std::is_enum_v<Value>)
    {
        out.fieldIsEnum   = true;
        out.isBitMap      = types::isEnumBitMapV<T>;
        out.fieldTypeName = schema::EnumTableOf<Value>::typeName;
        out.typeMatched   = (schema::EnumTableOf<Value>::typeHash == typeHash);

        if (out.typeMatched)
            out.index = schema::findEnumMember<Value>(memberHash);
    }
    return out;
}

/**
 * @brief Resolves an enum member against the type a field actually declares.
 *
 * The grammar names both halves -- "Duplex::FULL" -- and the type half is
 * checked rather than trusted, so naming an unrelated enum is caught here
 * instead of writing its value into the field.
 *
 * @param member Tuple member index, or TUPLE_NOT_FOUND for the field itself.
 *               A field storing a tuple is never an enum, so on a tuple member
 *               the member's own type is the authority.
 * @param list The registry id list.
 * @param registry Registry id.
 * @param field Field index.
 * @param typeHash Hash of the enum's name.
 * @param memberHash Hash of the member's name.
 * @return The resolution result.
 */
template <typename... Ts>
constexpr EnumResolution resolveEnumAt(RegistryIdList<Ts...> list, uint16_t registry,
                                       uint16_t field, uint16_t member,
                                       uint32_t typeHash, uint32_t memberHash)
{
    EnumResolution out;
    visitField(list, registry, field, [&]<typename FieldT>{
        if (member == schema::TUPLE_NOT_FOUND)
        {
            if constexpr (requires { typename FieldT::type; })
                out = resolveEnumOn<std::remove_cvref_t<typename FieldT::type>>(typeHash, memberHash);
        }
        else if constexpr (fieldHasSchemaV<FieldT>)
        {
            using Schema = SchemaOf<FieldT>;
            [&]<std::size_t... Is>(std::index_sequence<Is...>)
            {
                ([&]{
                    if (member == Is)
                        out = resolveEnumOn<std::remove_cvref_t<schema::tup::ElementAt<Schema, Is>>>(
                                typeHash, memberHash);
                }(), ...);
            }(std::make_index_sequence<schema::tupleMemberCount<Schema>()>{});
        }
    });
    return out;
}

/// @brief Whether a field rescopes into another registry, and which one.
struct FieldScope
{
    bool     isContainer = false;
    uint16_t registry = NOT_FOUND;
};

/**
 * @brief Reports whether a runtime-named field holds a child registry scope.
 *
 * A command binding one of these does not write a value, it moves where the
 * commands under it write, so the generator needs the registry the entries live
 * in rather than the field's own.
 *
 * @param list The registry id list.
 * @param registry Registry id.
 * @param field Field index.
 * @return Whether the field holds a child scope, and which registry it holds.
 */
template <typename... Ts>
constexpr FieldScope resolveScopeAt(RegistryIdList<Ts...> list, uint16_t registry, uint16_t field)
{
    FieldScope out;
    visitField(list, registry, field, [&]<typename FieldT>{
        if constexpr (IsRefContainer<FieldT> || IsOptionalRefContainer<FieldT> || IsOwnedListField<FieldT>)
        {
            out.isContainer = true;
            using Child = std::remove_cvref_t<typename FieldT::type>;
            if constexpr (requires { typename Child::type; })
                out.registry = registryIdV<typename Child::type>;
        }
    });
    return out;
}

/**
 * @brief Identifies the registry list *and* every field in it. Folds each registry's
 * field hashes in after its name, so inserting, renaming or reordering a field
 * in a registry struct changes the value. Without that, a field inserted mid list
 * would shift every index below it while leaving the file hash untouched, and a
 * stale binary would bind commands to the wrong fields.
 */
template <typename ENUM>
constexpr uint32_t foldFields(uint32_t h)
{
    if constexpr (hasHashesV<ENUM>)
    {
        auto& hashes = HashConfigRegistry<ENUM>::hashes;
        for (std::size_t i = 0; i < registrySlotsV<ENUM>; ++i)
        {
            h ^= hashes[i];
            h *= 0x01000193;
        }
    }
    else
    {
        // No hash table, but its slot count still shifts every id behind it.
        h ^= static_cast<uint32_t>(registrySlotsV<ENUM>);
        h *= 0x01000193;
    }
    return h;
}

/// @brief FNV-1a over every registry's name and fields, via foldFields(); the whole-schema fingerprint @ref REGISTRY_FIELD_HASH is built from.
template <typename... Ts>
constexpr uint32_t listFieldHash(RegistryIdList<Ts...>)
{
    uint32_t h = 0x811C9DC5;
    ((h ^= Ts::hash, h *= 0x01000193,
      h = foldFields<typename Ts::type>(h)), ...);
    return h;
}

/// @brief Fingerprint of the whole registry schema; a stale compiled binary's recorded value differs when any registry or field changes.
inline constexpr uint32_t REGISTRY_FIELD_HASH = listFieldHash(RegistryEntries{});

}

#endif // CONFIG_FIELD_RESOLVER_HPP
