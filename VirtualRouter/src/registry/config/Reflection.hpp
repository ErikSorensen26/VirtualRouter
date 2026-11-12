/**
 * @file Reflection.hpp
 * @brief Compile-time reflection core every other file in this directory is built on.
 * @ingroup CONFIG
 */

#ifndef CONFIG_REFLECTION_HPP
#define CONFIG_REFLECTION_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "registry/config/ConfigTypes.hpp"
#include "utils/TokenHash.hpp"

namespace config::refl
{
/// @brief True for the field objects a registry is made of; every field class sets `isConfigField`.
template <typename T>
concept IsConfigField = requires { T::isConfigField; } && T::isConfigField;

/**
 * @brief True when a data member's type declares `isConfigField`.
 *
 * Asked by member identifier rather than by @ref IsConfigField: a member named
 * by a loop variable is not constant, so its type cannot be spliced into a
 * concept's template argument. Reading the type's own members through
 * reflection needs no splice, and answers the same question.
 *
 * @param member A reflected non-static data member.
 */
consteval bool isFieldMember(std::meta::info member)
{
    const std::meta::info type = std::meta::type_of(member);
    if (!std::meta::is_class_type(type))
        return false;
    for (std::meta::info nested : std::meta::members_of(type, std::meta::access_context::unchecked()))
        if (std::meta::has_identifier(nested) && std::meta::identifier_of(nested) == "isConfigField")
            return true;
    return false;
}

/**
 * @brief Every config field member of @p type, in declaration order.
 *
 * Non-field data members (caches, flags) are skipped rather than rejected, so a
 * registry can carry state of its own beside its fields.
 *
 * @param type Type to inspect; must be complete.
 * @return The reflected data members satisfying @ref isFieldMember.
 */
consteval std::vector<std::meta::info> fieldsOf(std::meta::info type)
{
    std::vector<std::meta::info> out;
    for (std::meta::info member : std::meta::nonstatic_data_members_of(type, std::meta::access_context::unchecked()))
        if (isFieldMember(member))
            out.push_back(member);
    return out;
}

/**
 * @brief The field members of @p Base, computed once per translation unit.
 *
 * Every question below (which member is field I, what is it called, what hooks
 * does it have) starts from the field list, and the list is a scan of all of the
 * struct's data members plus a scan of each member's own type. Re-deriving it
 * per field made a registry with N fields cost N*N scans per instantiation,
 * which is what made a single translation unit sit at multiple gigabytes of
 * compiler memory. Materializing it once into static storage makes each later
 * lookup an index into an array.
 */
template <typename Base>
inline constexpr auto fieldTable = std::define_static_array(fieldsOf(^^Base));

/// @brief Number of config fields @p Base declares.
template <typename Base>
consteval std::size_t fieldCount()
{
    return fieldTable<Base>.size();
}

/**
 * @brief The reflected data member holding field @p I of @p Base.
 *
 * @tparam Base Registry struct to inspect.
 * @tparam I    Zero-based field index, in declaration order.
 */
template <typename Base, std::size_t I>
consteval std::meta::info fieldAt()
{
    return fieldTable<Base>[I];
}

/// @brief The reflected data member holding field @p i of @p Base, named at runtime.
template <typename Base>
consteval std::meta::info fieldAt(std::size_t i)
{
    return fieldTable<Base>[i];
}

/// @brief Pointer-to-member of field @p I of @p Base, for matching against a caller's `&Base::FIELD`.
template <typename Base, std::size_t I>
consteval auto memberPointerAt()
{
    return &[:fieldTable<Base>[I]:];
}

/**
 * @brief The fold behind @ref fieldIndexOf: field @p M's index, or the field count.
 *
 * Pointers to members of different types cannot be compared, so the type is
 * checked first and the comparison made only for the one field whose type is
 * @p M's. Comparing member-pointer values directly is a constant expression.
 *
 * The earlier form wrapped both sides in @c std::meta::reflect_constant and
 * compared the results. That is correct but runs the constant evaluator once
 * per field per accessor instantiation -- quadratic in the field count over a
 * registry .cpp's explicit instantiations, and the source of gigabytes of
 * compiler memory on the largest registries.
 *
 * @tparam Base Registry struct the member belongs to.
 * @tparam M    Pointer to one of @p Base's config field members.
 */
template <typename Base, auto M, std::size_t... Is>
consteval std::size_t fieldIndexOfFold(std::index_sequence<Is...>)
{
    std::size_t found = sizeof...(Is);

    ([&]{
        if constexpr (std::is_same_v<decltype(memberPointerAt<Base, Is>()), decltype(M)>)
            if (memberPointerAt<Base, Is>() == M)
                found = Is;
    }(), ...);

    return found;
}

/**
 * @brief Zero-based index of the field named by the member pointer @p M.
 *
 * The field itself is the name a registry's call sites write -- `get<&OspfRegistry::AREA>()`
 * -- so the index is recovered by matching the pointer against each member the
 * field table already holds, rather than by keeping a parallel enum of field names.
 *
 * The comparison is a fold over the field indices because a splice needs a
 * constant index: the member named by @p M cannot be looked up any other way.
 *
 * @tparam Base Registry struct the member belongs to.
 * @tparam M    Pointer to one of @p Base's config field members.
 */
template <typename Base, auto M>
consteval std::size_t fieldIndexOf()
{
    constexpr std::size_t n = fieldCount<Base>();
    const std::size_t found = fieldIndexOfFold<Base, M>(std::make_index_sequence<n>{});

    if (found == n)
        throw "the member pointer does not name a config field of this registry";
    return found;
}

/**
 * @brief @ref fieldIndexOf, computed once per (registry, field) rather than per use.
 *
 * A registry's accessors ask the same question up to four times -- get,
 * getValue, getInherited, getDefault -- and the answer is a fold over every
 * field. Materializing it in a variable template makes the fold run once.
 */
template <typename Base, auto M>
inline constexpr std::size_t fieldIndexV = fieldIndexOf<Base, M>();

/// @brief The declared name of field @p I, as it appears in the struct.
template <typename Base, std::size_t I>
consteval std::string_view fieldName()
{
    return std::meta::identifier_of(fieldAt<Base, I>());
}

/// @brief The declared name of field @p i, named at runtime.
template <typename Base>
consteval std::string_view fieldName(std::size_t i)
{
    return std::meta::identifier_of(fieldAt<Base>(i));
}

/// @brief FNV-1a hash of field @p I's name; the grammar's handle on the field.
template <typename Base, std::size_t I>
consteval uint32_t fieldHash()
{
    return utils::tokenHash(fieldName<Base, I>());
}

/**
 * @brief Every field name hash of @p Base, followed by the hash of "COUNT".
 *
 * Indexed by field position, which is what lets a field name looked up by hash
 * land on the right index.
 *
 * The field list is walked once here rather than through fieldName() per index:
 * every one of those walks all members of the registry again, and a registry
 * with a couple of hundred fields runs past the constant-evaluation operation
 * limit doing that quadratically.
 */
template <typename Base>
consteval auto makeHashes()
{
    constexpr auto fields = fieldTable<Base>;
    std::array<uint32_t, fields.size() + 1> out{};
    for (std::size_t i = 0; i < fields.size(); ++i)
        out[i] = utils::tokenHash(std::meta::identifier_of(fields[i]));
    out[fields.size()] = utils::tokenHash("COUNT");
    return out;
}

/**
 * @brief The name of field @p I in storage that survives constant evaluation.
 *
 * `identifier_of` returns a view into reflection state, which is only valid
 * while constant-evaluating; anything the running binary reads has to be copied
 * into static storage first, which is what define_static_string does.
 */
template <typename Base, std::size_t I>
consteval std::string_view fieldStaticName()
{
    return std::string_view(std::define_static_string(std::string(fieldName<Base, I>())));
}

/// @brief The declared type of field @p I of @p Base.
template <typename Base, std::size_t I>
using FieldTypeAt = typename [:std::meta::type_of(fieldAt<Base, I>()):];

/**
 * @brief The field object at @p I of @p base.
 *
 * The splice is parenthesized because `decltype(auto)` deduces the *declared*
 * type of an unparenthesized class member access, which would return the field
 * object by value -- and a field owns atomics and a child map.
 */
template <typename Base, std::size_t I>
constexpr decltype(auto) fieldOf(Base& base) noexcept
{
    return (base.[:fieldAt<Base, I>():]);
}

/// @brief The field object at @p I of @p base, const-qualified.
template <typename Base, std::size_t I>
constexpr decltype(auto) fieldOf(const Base& base) noexcept
{
    return (base.[:fieldAt<Base, I>():]);
}

// ANNOTATED HOOKS

/**
 * @brief Field marker: this field has a callback, supplied in the registry's .cpp.
 *
 * Written `[[= config::CB{}]]` beside the field. Naming the callback after the
 * field (`SHUTDOWN_CB`) was a convention nothing checked; the marker is what
 * builds the callbacks object, so a field either carries it and appears in that
 * object, or has no callback at all.
 */
struct CB
{
};

/// @brief Field marker: this field has a validator, supplied in the registry's .cpp.
struct VB
{
};

/**
 * @brief The callbacks object of a registry, completed by @ref config::defineHooks.
 *
 * Empty until the registry's .cpp runs that, and only that translation unit ever
 * completes it: everywhere else a registry's annotated hooks are found through
 * the field annotations plus the blob the .cpp hands back (@ref
 * config::Registry::callbacksBlob), so no other file mentions a hook by name.
 *
 * @tparam RegistryT Registry struct whose callbacks this holds.
 */
template <typename RegistryT>
struct CallbacksFor
{
};

/// @brief The validators object of a registry, completed by @ref config::defineHooks.
template <typename RegistryT>
struct ValidatorsFor
{
};

/**
 * @brief One callback entry: the signature the field's kind requires, and nothing else.
 *
 * Deleted default construction is the whole validation: a top-level hooks object
 * with a missing initializer is ill-formed, whichever field was forgotten.
 *
 * @tparam Field The field this entry belongs to; picks the signature through @ref HookSig.
 */
template <typename Field>
struct CallbackSlot
{
    using Sig = typename HookSig<Field>::Apply; ///< Signature @ref HookSig derives for the field.

    Sig fn; ///< The callback, as written in the registry's .cpp.

    CallbackSlot() = delete;

    /// @brief Accepts any callable convertible to @ref Sig (a captureless lambda, usually).
    template <typename F>
    CallbackSlot(F f) : fn(f)
    {
    }
};

/// @brief One validator entry, the @ref VB counterpart of @ref CallbackSlot.
template <typename Field>
struct ValidatorSlot
{
    using Sig = typename HookSig<Field>::Validate; ///< Signature @ref HookSig derives for the field.

    Sig fn; ///< The validator, as written in the registry's .cpp.

    ValidatorSlot() = delete;

    /// @brief Accepts any callable convertible to @ref Sig.
    template <typename F>
    ValidatorSlot(F f) : fn(f)
    {
    }
};

/**
 * @brief True when @p field carries the annotation @p tag.
 *
 * @param field A reflected data member of a registry.
 * @param tag   A reflection of one of the marker types above.
 */
consteval bool hasAnnotation(std::meta::info field, std::meta::info tag)
{
    return !std::meta::annotations_of_with_type(field, tag).empty();
}

/// @brief True when field @p I of @p Base is marked `[[= CB{}]]`.
template <typename Base, std::size_t I>
consteval bool isCallback()
{
    return hasAnnotation(fieldAt<Base, I>(), ^^CB);
}

/// @brief True when field @p I of @p Base is marked `[[= VB{}]]`.
template <typename Base, std::size_t I>
consteval bool isValidator()
{
    return hasAnnotation(fieldAt<Base, I>(), ^^VB);
}

/**
 * @brief Where field @p I of @p Base sits among the fields carrying @p Tag.
 *
 * The hooks object is generated in declaration order over the marked fields
 * only, so this is the entry @p I occupies in it -- the shape of the object is
 * this ordinal, not a lookup table.
 */
template <typename Base, std::size_t I, std::meta::info Tag>
consteval std::size_t annotationOrdinal()
{
    constexpr auto fields = fieldTable<Base>;
    std::size_t n = 0;
    for (std::size_t k = 0; k < I; ++k)
        if (hasAnnotation(fields[k], Tag))
            ++n;
    return n;
}

/// @brief Complete @p CallbacksFor / @p ValidatorsFor for the registry @p reg.
///
/// Called from a `consteval { }` block in the registry's .cpp, which is the only
/// place `define_aggregate` is allowed to run. One member per marked field, named
/// exactly as the field is, so the .cpp's designated initializers are the field
/// names themselves.
consteval void defineHooksFor(std::meta::info reg)
{
    std::vector<std::meta::info> callbacks;
    std::vector<std::meta::info> validators;

    for (std::meta::info field : fieldsOf(reg))
    {
        const bool cb = hasAnnotation(field, ^^CB);
        const bool vb = hasAnnotation(field, ^^VB);
        if (!cb && !vb)
            continue;

        std::meta::data_member_options options;
        options.name = std::define_static_string(std::meta::identifier_of(field));
        const std::meta::info fieldType = std::meta::type_of(field);

        if (cb)
            callbacks.push_back(std::meta::data_member_spec(std::meta::substitute(^^CallbackSlot, {fieldType}), options));
        if (vb)
            validators.push_back(std::meta::data_member_spec(std::meta::substitute(^^ValidatorSlot, {fieldType}), options));
    }

    if (!callbacks.empty())
        std::meta::define_aggregate(std::meta::substitute(^^CallbacksFor, {reg}), callbacks);
    if (!validators.empty())
        std::meta::define_aggregate(std::meta::substitute(^^ValidatorsFor, {reg}), validators);
}
}

namespace config
{
using refl::CB; ///< Mark a field `[[= CB{}]]` to give it a callback.
using refl::VB; ///< Mark a field `[[= VB{}]]` to give it a validator.

/// @brief The callbacks object type of @p Reg, completed by @ref defineHooks.
template <std::meta::info Reg>
consteval std::meta::info hooksOf()
{
    return std::meta::substitute(^^refl::CallbacksFor, {Reg});
}

/// @brief The validators object type of @p Reg, completed by @ref defineHooks.
template <std::meta::info Reg>
consteval std::meta::info validatorsOf()
{
    return std::meta::substitute(^^refl::ValidatorsFor, {Reg});
}

/// @brief Completes @p Registry's callbacks and validators objects for this translation unit.
template <typename Registry>
consteval void defineHooks()
{
    refl::defineHooksFor(^^Registry);
}
}

#endif // CONFIG_REFLECTION_HPP
