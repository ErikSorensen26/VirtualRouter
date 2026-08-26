/**
 * @file ActionBuilder.hpp
 * @brief The macros an action group is written in, mirroring ConfigBuilder.hpp.
 * @ingroup ACTION
 *
 * One entry list expands into the enum, its hash table, and the
 * ActionRegistry holding the entries -- same derivation discipline as
 * DEFINE_CONFIG_GROUP, same X-first-parameter convention as ATOMIC_FIELD etc.
 * so one ACTION_LIST(X) re-expands through a different X per pass.
 *
 * @see ActionTable.hpp, which gathers action groups into the group list.
 */

#ifndef ACTION_BUILDER_HPP
#define ACTION_BUILDER_HPP

#include "registry/action/ActionRegistry.hpp" // IWYU pragma: keep
#include "registry/action/ActionTraits.hpp" // IWYU pragma: keep
#include "registry/RegistryHash.hpp" // IWYU pragma: keep

namespace action
{
#define ACTION_CAT_(a, b) a##b
#define ACTION_CAT(a, b) ACTION_CAT_(a, b)

#define ACTION_TAIL(first, ...) __VA_ARGS__
#define ACTION_STRIP_LEADING_COMMA(...) ACTION_TAIL(__VA_ARGS__)

// Actions
#define ACTION_ENTRY(X, NAME, TYPE, ACTION)         X(NAME, 0, TYPE, ACTION)
#define TRAVERSAL_ENTRY(X, NAME, TYPE, ACTION, REG) X(NAME, 1, TYPE, ACTION)

//#define ACTION_ENUM_ENTRY(NAME, KIND, TYPE, ACTION, REG) NAME,
//#define ACTION_HASH_ENTRY(NAME, KIND, TYPE, ACTION, REG) registry::tokenHash(#NAME),

#define ACTION_ENTRY_TYPE_0(T, ACTION, REG) action::Action<T, ACTION>
#define ACTION_ENTRY_TYPE_1(T, ACTION, REG) action::Traversal<T, ACTION, REG>

#define ACTION_ENTRY_TYPE(NAME, KIND, T, ACTION, REG) \
    , ACTION_CAT(ACTION_ENTRY_TYPE_, KIND)(T, ACTION, REG)

/// @brief Expands one action group from a single ACTION_LIST.
#define DEFINE_ACTION_GROUP(NAME, LIST) \
    enum class NAME { LIST(ACTION_ENUM_ENTRY, NAME) COUNT }; \
    static constexpr uint32_t NAME##Hashes[] = \
    { LIST(CONFIG_HASH_ENTRY, NAME) registry::tokenHash("COUNT") }; \
    template <> \
    struct HashActionRegistry<NAME> \
    { static constexpr decltype(NAME##Hashes)& hashes = NAME##Hashes; }; \
    struct NAME##Registry : public ActionRegistry<NAME, LIST(ACTION_ENTRY_TYPE)> {}; \
    template <> \
    struct ActionRegistryOf<NAME> { using type = NAME##Registry; };
}

#endif // ACTION_BUILDER_HPP
