/**
 * @file ConfigBuilder.hpp
 * @brief The macros a registry is written in, and everything generated from one.
 * @ingroup CONFIG
 *
 * @see ConfigFieldResolver.hpp, which gathers the registries into the id list.
 */

#ifndef CONFIG_BUILDER_HPP
#define CONFIG_BUILDER_HPP

#include <type_traits> // IWYU pragma: keep
#include <string_view> // IWYU pragma: keep
#include <cstdint> // IWYU pragma: keep

#include "registry/TupleSchema.hpp" // IWYU pragma: keep
#include "utils/TokenHash.hpp" // IWYU pragma: keep
#include "registry/config/ConfigTraits.hpp" // IWYU pragma: keep
#include "registry/config/ConfigDefaultTable.hpp" // IWYU pragma: keep
#include "registry/config/ConfigRegistry.hpp" // IWYU pragma: keep
#include "registry/config/ConfigReference.hpp" // IWYU pragma: keep
#include "registry/FieldAccessor.hpp" // IWYU pragma: keep

#define TODO

#define CONFIG_CAT_(a, b) a##b
#define CONFIG_CAT(a, b) CONFIG_CAT_(a, b)

#define CONFIG_TAIL(first, ...) __VA_ARGS__
#define CONFIG_STRIP_LEADING_COMMA(...) CONFIG_TAIL(__VA_ARGS__)

// OwnedListField
#define OWNED_LIST_FIELD(X, E, NAME, TYPE, KEY)                     X(E, OwnedListField, NAME, TYPE, 0, ~, 0, 3, KEY)
#define OWNED_LIST_FIELD_CB(X, E, NAME, TYPE, KEY)                  X(E, OwnedListField, NAME, TYPE, 0, ~, 4, 4, KEY)
#define OWNED_LIST_FIELD_CB_VA(X, E, NAME, TYPE, KEY)               X(E, OwnedListField, NAME, TYPE, 0, ~, 8, 5, KEY)

// AtomicField
#define ATOMIC_FIELD(X, E, NAME, TYPE, DEF)                         X(E, AtomicField, NAME, TYPE, 1, DEF, 0, 0, ~)
#define ATOMIC_FIELD_CB(X, E, NAME, TYPE, DEF)                      X(E, AtomicField, NAME, TYPE, 1, DEF, 2, 1, ~)
#define ATOMIC_FIELD_CB_VA(X, E, NAME, TYPE, DEF)                   X(E, AtomicField, NAME, TYPE, 1, DEF, 6, 2, ~)

// OptionalAtomicField
#define OPTIONAL_ATOMIC_FIELD(X, E, NAME, TYPE)                     X(E, OptionalAtomicField, NAME, TYPE, 0, ~, 0, 0, ~)
#define OPTIONAL_ATOMIC_FIELD_CB(X, E, NAME, TYPE)                  X(E, OptionalAtomicField, NAME, TYPE, 0, ~, 1, 1, ~)
#define OPTIONAL_ATOMIC_FIELD_CB_VA(X, E, NAME, TYPE)               X(E, OptionalAtomicField, NAME, TYPE, 0, ~, 5, 2, ~)

// ListField
#define LIST_FIELD(X, E, NAME, TYPE)                                X(E, ListField, NAME, TYPE, 0, ~, 0, 0, ~)
#define LIST_FIELD_CB(X, E, NAME, TYPE)                             X(E, ListField, NAME, TYPE, 0, ~, 3, 1, ~)
#define LIST_FIELD_CB_VA(X, E, NAME, TYPE)                          X(E, ListField, NAME, TYPE, 0, ~, 7, 2, ~)

// ValueField
#define VALUE_FIELD(X, E, NAME, TYPE)                               X(E, ValueField, NAME, TYPE, 0, ~, 0, 0, ~)
#define VALUE_FIELD_CB(X, E, NAME, TYPE)                            X(E, ValueField, NAME, TYPE, 0, ~, 1, 1, ~)
#define VALUE_FIELD_CB_VA(X, E, NAME, TYPE)                         X(E, ValueField, NAME, TYPE, 0, ~, 5, 2, ~)

// RegistryContainer
#define REGISTRY_CONTAINER(X, E, NAME, TYPE)                        X(E, RegistryContainer, NAME, TYPE, 0, ~, 0, 0, ~)

// OptionalRegistryContainer
#define OPTIONAL_REGISTRY_CONTAINER(X, E, NAME, TYPE)               X(E, OptionalRegistryContainer, NAME, TYPE, 0, ~, 0, 0, ~)
#define OPTIONAL_REGISTRY_CONTAINER_CB(X, E, NAME, TYPE)            X(E, OptionalRegistryContainer, NAME, TYPE, 0, ~, 1, 1, ~)
#define OPTIONAL_REGISTRY_CONTAINER_CB_VA(X, E, NAME, TYPE)         X(E, OptionalRegistryContainer, NAME, TYPE, 0, ~, 5, 2, ~)

#define CONFIG_ENUM_ENTRY(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) NAME,
#define CONFIG_HASH_ENTRY(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) utils::tokenHash(#NAME),

#define CONFIG_DEF_ENTRY_SPEC_1(E, NAME, DEF) \
    template <> \
    struct Entry<E, E::NAME> \
    { \
        static constexpr bool has = true; \
        template <typename T> \
        static constexpr T get() noexcept { return static_cast<T>(DEF); } \
    };
#define CONFIG_DEF_ENTRY_SPEC_0(E, NAME, DEF)

#define CONFIG_DEF_ENTRY(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) \
    CONFIG_CAT(CONFIG_DEF_ENTRY_SPEC_, HASDEF)(E, NAME, DEF)

#define CONFIG_CBV_SPEC_1(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE*);
#define CONFIG_CBV_SPEC_2(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE&);
#define CONFIG_CBV_SPEC_3(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE&, bool);
#define CONFIG_CBV_SPEC_4(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE*, const KEY&);
#define CONFIG_CBV_SPEC_5(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE*); \
    bool NAME##_VA(config::Context&, TYPE&);
#define CONFIG_CBV_SPEC_6(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE&); \
    bool NAME##_VA(config::Context&, TYPE&);
#define CONFIG_CBV_SPEC_7(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE&, bool); \
    bool NAME##_VA(config::Context&, TYPE&);
#define CONFIG_CBV_SPEC_8(NAME, TYPE, KEY) \
    void NAME##_CB(config::Context&, TYPE*, const KEY&); \
    bool NAME##_VA(config::Context&, KEY&);
#define CONFIG_CBV_SPEC_0(NAME, TYPE, KEY)

#define CONFIG_CBH_VALID_ENTRY(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) \
    CONFIG_CAT(CONFIG_CBV_SPEC_, CBV)(NAME, TYPE, KEY) \

#define CONFIG_FIELD_SPEC_0(KIND, TYPE, E, NAME, KEY) KIND<TYPE>
#define CONFIG_FIELD_SPEC_1(KIND, TYPE, E, NAME, KEY) KIND<TYPE, E##Handlers::NAME##_CB>
#define CONFIG_FIELD_SPEC_2(KIND, TYPE, E, NAME, KEY) KIND<TYPE, E##Handlers::NAME##_CB, E##Handlers::NAME##_VA>
#define CONFIG_FIELD_SPEC_3(KIND, TYPE, E, NAME, KEY) KIND<TYPE, KEY>
#define CONFIG_FIELD_SPEC_4(KIND, TYPE, E, NAME, KEY) KIND<TYPE, KEY, E##Handlers::NAME##_CB>
#define CONFIG_FIELD_SPEC_5(KIND, TYPE, E, NAME, KEY) KIND<TYPE, KEY, E##Handlers::NAME##_CB, E##Handlers::NAME##_VA>

#define CONFIG_FIELDTUPLE_ENTRY(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) \
    , CONFIG_CAT(CONFIG_FIELD_SPEC_, SPEC)(KIND, TYPE, E, NAME, KEY)

/**
 * @brief Declares a registry's heavy members as instantiated in its own .cpp, not every translation unit that uses it.
 *
 * Paired with @ref DEFINE_CONFIG_REGISTRY_INSTANTIATE, which does the actual
 * instantiation. The constructors are declared by the registry and defined
 * there too rather than inherited with `using`, since an inherited
 * constructor is emitted in every translation unit that uses it.
 */
#define CONFIG_REGISTRY_EXTERN(NAME) \
    extern template void NAME##Registry::sub::removeMask(); \
    extern template void NAME##Registry::sub::setMask(NAME##Registry::sub::sub*);

#define CONFIG_FIELD_INSTANTIATE_GET(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) \
    template decltype(auto) config::E##Registry::sub::get<config::E::NAME>(); \
    template decltype(auto) config::E##Registry::sub::get<config::E::NAME>() const; \
    template decltype(auto) config::E##Registry::sub::getValue<config::E::NAME>(); \
    template const config::E##Registry::sub::FieldTypeAt<config::E::NAME>& config::E##Registry::sub::getValue<config::E::NAME>() const; \
    template config::E##Registry::sub::FieldTypeAt<config::E::NAME>* config::E##Registry::sub::getInherited<config::E::NAME>(); \
    template const config::E##Registry::sub::FieldTypeAt<config::E::NAME>* config::E##Registry::sub::getInherited<config::E::NAME>() const;

#define CONFIG_FIELD_INSTANTIATE_DEFAULT_1(E, NAME) \
    template config::E##Registry::sub::FieldTypeAt<config::E::NAME>::type config::E##Registry::sub::getDefault<config::E::NAME>() const;
#define CONFIG_FIELD_INSTANTIATE_DEFAULT_0(E, NAME)

#define CONFIG_FIELD_INSTANTIATE_ENTRY(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) \
    CONFIG_FIELD_INSTANTIATE_GET(E, KIND, NAME, TYPE, HASDEF, DEF, CBV, SPEC, KEY) \
    CONFIG_CAT(CONFIG_FIELD_INSTANTIATE_DEFAULT_, HASDEF)(E, NAME)

/**
 * @brief Instantiates one registry's heavy members in its own .cpp, matching @ref CONFIG_REGISTRY_EXTERN's declarations.
 *
 * Invoked once, from the .cpp paired with the header that calls
 * @ref DEFINE_CONFIG_REGISTRY(NAME, LIST) with the same NAME and LIST, so the
 * constructors, `removeMask`/`setMask`, every field's accessors, and the
 * serializer specialization are each compiled exactly once rather than in
 * every translation unit that uses the registry.
 */
#define DEFINE_CONFIG_REGISTRY_INSTANTIATE(NAME, LIST) \
    config::NAME##Registry::NAME##Registry() = default; \
    config::NAME##Registry::~NAME##Registry() = default; \
    config::NAME##Registry::NAME##Registry(utils::Any& p) noexcept : sub(p) {} \
    config::NAME##Registry::NAME##Registry(utils::Any& p, sub& mask) : sub(p, mask) {} \
    template void config::NAME##Registry::sub::removeMask(); \
    template void config::NAME##Registry::sub::setMask(config::NAME##Registry::sub::sub*); \
    LIST(CONFIG_FIELD_INSTANTIATE_ENTRY, NAME) \
    template void config::serializer::ConfigSerializer::serialize<config::NAME, config::NAME##Registry>(config::NAME##Registry&)

/**
 * @brief Declares a whole registry -- its field enum, hash table, defaults, and `ConfigRegistry` type -- from one FIELD_LIST macro.
 *
 * @p LIST is a macro taking `(X, NAME)` that expands `X` once per field, each
 * call carrying that field's kind, name, type, default, callback shape, and
 * key; this macro feeds it `CONFIG_ENUM_ENTRY`, `CONFIG_HASH_ENTRY`,
 * `CONFIG_DEF_ENTRY`, and `CONFIG_FIELDTUPLE_ENTRY` in turn to build the
 * `NAME` enum, `NAME##Hashes`, `Entry<NAME, ...>` specializations, and
 * `NAME##Fields`/`NAME##Registry` respectively, so a single field list stays
 * the one source of truth for all of them.
 *
 * @param NAME Enum/registry name, e.g. `Ospf`; also the prefix for every
 *             generated symbol (`NAME##Registry`, `NAME##Handlers`, ...).
 * @param LIST The FIELD_LIST macro declaring this registry's fields.
 */
#define DEFINE_CONFIG_REGISTRY(NAME, LIST) \
    namespace config { \
    namespace NAME##Handlers { LIST(CONFIG_CBH_VALID_ENTRY, NAME) } \
    enum class NAME { LIST(CONFIG_ENUM_ENTRY, NAME) COUNT }; \
    inline constexpr uint32_t NAME##Hashes[] = \
    { LIST(CONFIG_HASH_ENTRY, NAME) utils::tokenHash("COUNT") }; \
    template <> \
    struct HashConfigRegistry<NAME> \
    { static constexpr decltype(NAME##Hashes)& hashes = NAME##Hashes; }; \
    LIST(CONFIG_DEF_ENTRY, NAME) \
    struct NAME##Fields : FieldTuple< \
        CONFIG_STRIP_LEADING_COMMA(LIST(CONFIG_FIELDTUPLE_ENTRY, NAME)) \
    > {}; \
    struct NAME##Registry : public ConfigRegistry<NAME##Registry, NAME, NAME##Fields> \
    { \
        using sub = ConfigRegistry<NAME##Registry, NAME, NAME##Fields>; \
        NAME##Registry(); \
        ~NAME##Registry(); \
    private: \
        template <typename T, typename K, auto A, auto V> friend class OwnedListField; \
        template <IsOwnedListField> friend class OwnedListFieldAccessor; \
        explicit NAME##Registry(utils::Any& p) noexcept; \
        NAME##Registry(utils::Any& p, sub& mask); \
    }; \
    template <> \
    struct ConfigRegistryOf<NAME> { using type = NAME##Registry; }; \
    CONFIG_REGISTRY_EXTERN(NAME) }

#define DEFINE_CONFIG_REGISTRY_WITH_CONTEXT(NAME, LIST, D) \
    namespace config { \
    namespace NAME##Handlers { LIST(CONFIG_CBH_VALID_ENTRY, NAME) } \
    enum class NAME { LIST(CONFIG_ENUM_ENTRY, NAME) COUNT }; \
    inline constexpr uint32_t NAME##Hashes[] = \
    { LIST(CONFIG_HASH_ENTRY, NAME) utils::tokenHash("COUNT") }; \
    template <> \
    struct HashConfigRegistry<NAME> \
    { static constexpr decltype(NAME##Hashes)& hashes = NAME##Hashes; }; \
    LIST(CONFIG_DEF_ENTRY, NAME) \
    struct NAME##Fields : FieldTuple< \
        CONFIG_STRIP_LEADING_COMMA(LIST(CONFIG_FIELDTUPLE_ENTRY, NAME)) \
    > {}; \
    struct NAME##Registry : public ConfigRegistry<NAME##Registry, NAME, NAME##Fields> \
    { \
        using sub = ConfigRegistry<NAME##Registry, NAME, NAME##Fields>; \
        using ContextType = D; \
        NAME##Registry(); \
        ~NAME##Registry(); \
    private: \
        template <typename T, typename K, auto A, auto V> friend class OwnedListField; \
        template <IsOwnedListField> friend class OwnedListFieldAccessor; \
        explicit NAME##Registry(utils::Any& p) noexcept; \
        NAME##Registry(utils::Any& p, sub& mask); \
    }; \
    template <> \
    struct ConfigRegistryOf<NAME> { using type = NAME##Registry; }; \
    CONFIG_REGISTRY_EXTERN(NAME) }

// FUNCTION CREATION

namespace config
{
template <typename T>
struct FnTraits;

template <typename T>
struct FnTraits<void(*)(config::Context&, T&)>
    { using Ret = void; using T1 = T&; using T2 = void; };
template <typename T>
struct FnTraits<void(*)(config::Context&, T*)>
    { using Ret = void; using T1 = T*; using T2 = void; };
template <typename T>
struct FnTraits<void(*)(config::Context&, T&, bool)>
    { using Ret = void; using T1 = T&; using T2 = bool; };
template <typename T, typename K>
struct FnTraits<void(*)(config::Context&, T*, const K&)>
    { using Ret = void; using T1 = T*; using T2 = const K&; };
template <typename T>
struct FnTraits<bool(*)(config::Context&, T&)>
    { using Ret = bool; using T1 = T&; using T2 = void; };
}

#define CONFIG_FN_GLUE(A, B) A B
#define CONFIG_VA_INVOKE(MACRO, ARGS) CONFIG_FN_GLUE(MACRO, ARGS)

#define CONFIG_GET_MACRO(_1, _2, _3, NAME, ...) NAME

#define CONFIG_EXPAND(X) X
#define CONFIG_DISPATCH_2(FUNC_NAME, TYPE, V1, V2) \
    static_assert(std::is_void_v<config::FnTraits<TYPE>::T2>, "this callback takes a third parameter; give it three parameter names"); \
    typename config::FnTraits<TYPE>::Ret FUNC_NAME( \
        config::Context& V1, \
        typename config::FnTraits<TYPE>::T1 V2)

#define CONFIG_DISPATCH_3(FUNC_NAME, TYPE, V1, V2, V3) \
    typename config::FnTraits<TYPE>::Ret FUNC_NAME( \
        config::Context& V1, \
        typename config::FnTraits<TYPE>::T1 V2, \
        typename config::FnTraits<TYPE>::T2 V3)

/**
 * @brief Declares an applier function's signature for a field, dispatched by its callback shape.
 *
 * The field's actual parameter types come from `FnTraits<decltype(applier)>`,
 * which @ref DEFINE_CONFIG_REGISTRY already pinned down from the `_CB` macro
 * the field was declared with (@ref CONFIG_CBV_SPEC_1 and friends); this
 * macro only supplies the function name and the parameter names the
 * definition uses, picking the two- or three-parameter dispatch macro by
 * how many of @p ... are given.
 *
 * @param REG   Registry name the field belongs to.
 * @param FIELD Field name within that registry.
 * @param ...   Parameter names for the generated signature (context, value[, extra]).
 */
#define DEFINE_CONFIG_APPLIER(REG, FIELD, ...) \
    CONFIG_EXPAND(CONFIG_VA_INVOKE( \
        CONFIG_EXPAND(CONFIG_GET_MACRO(__VA_ARGS__, CONFIG_DISPATCH_3, CONFIG_DISPATCH_2, )), \
        (config::REG##Handlers::FIELD##_CB, CONFIG_EXPAND(std::remove_const_t<decltype(config::REG##Registry::FieldTypeAt<config::REG::FIELD>::applier)>), __VA_ARGS__) \
    ))

/// @brief Same as @ref DEFINE_CONFIG_APPLIER, but declares the field's validator (which always returns `bool`) instead.
#define DEFINE_CONFIG_VALIDATOR(REG, FIELD, ...) \
    CONFIG_EXPAND(CONFIG_VA_INVOKE( \
        CONFIG_EXPAND(CONFIG_GET_MACRO(__VA_ARGS__, CONFIG_DISPATCH_3, CONFIG_DISPATCH_2, )), \
        (config::REG##Handlers::FIELD##_VA, CONFIG_EXPAND(std::remove_const_t<decltype(config::REG##Registry::FieldTypeAt<config::REG::FIELD>::validator)>), __VA_ARGS__) \
    ))

#endif // CONFIG_BUILDER_HPP
