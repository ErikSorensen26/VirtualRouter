/**
 * @file ActionBuilder.hpp
 * @brief The macros an action registry is written in, mirroring ConfigBuilder.hpp.
 * @ingroup ACTION
 *
 * One entry list expands into the enum, its hash table, and the
 * ActionRegistry holding the entries -- same derivation discipline as
 * DEFINE_ACTION_REGISTRY, same X-first-parameter convention as ATOMIC_FIELD etc.
 * so one ACTION_LIST(X) re-expands through a different X per pass.
 *
 * @see ActionTable.hpp, which gathers action registries into the registry list.
 */

#ifndef ACTION_BUILDER_HPP
#define ACTION_BUILDER_HPP

#include "registry/action/ActionRegistry.hpp" // IWYU pragma: keep
#include "registry/action/ActionTraits.hpp" // IWYU pragma: keep
#include "utils/TokenHash.hpp" // IWYU pragma: keep

#include <cstddef>
#include <string_view>

#define ACTION_CAT_(a, b) a##b
#define ACTION_CAT(a, b) ACTION_CAT_(a, b)

#define ACTION_TAIL(first, ...) __VA_ARGS__
#define ACTION_STRIP_LEADING_COMMA(...) ACTION_TAIL(__VA_ARGS__)

#define ACTION_EXTRACT_TYPE(T, NAME) T
#define ACTION_EXTRACT_NAME(T, NAME) NAME

#define ACTION_GET_TYPE(T) ACTION_EXTRACT_TYPE T
#define ACTION_GET_NAME(T) ACTION_EXTRACT_NAME T

#define ACTION_HANDLERS_(NAME) NAME##Handlers
#define ACTION_HANDLERS(NAME) ACTION_HANDLERS_(NAME)

// Actions
#define SIMPLE_ACTION(X, T, NAME)              X(T, NAME, 0, ~, ~)
#define COMPLEX_ACTION(X, T, NAME, ARG)        X(T, NAME, 1, ARG, ~)
#define TRAVERSAL_ACTION(X, T, NAME, ARG, REG) X(T, NAME, 2, ARG, REG)
#define SHOW_ACTION(X, T, NAME, FORMAT)        X(T, NAME, 3, action::ShowHashes, FORMAT)

#define ACTION_ENUM_ENTRY(T, NAME, KIND, ARG, REG) NAME,
#define ACTION_HASH_ENTRY(T, NAME, KIND, ARG, REG) utils::tokenHash(#NAME),

#define ACTION_ENTRY_0(T, NAME, KIND, ARG, REG) \
    void NAME##_FN(T&);
#define ACTION_ENTRY_1(T, NAME, KIND, ARG, REG) \
    void NAME##_FN(T&, ARG&);
#define ACTION_ENTRY_2(T, NAME, KIND, ARG, REG) \
    REG::ctx* NAME##_FN(std::span<cli::Token*>&, T&, ARG&); \
    inline void NAME##_HELPER(std::span<cli::Token*>& toks, T& ctx, ARG& args) \
    { REG::ctx* t = NAME##_FN(toks, ctx, args); REG::dispatch(toks, *t); }
#define ACTION_ENTRY_3(T, NAME, KIND, ARG, FORMAT) \
    inline void NAME##_FN(T& ctx, ARG& words) { action::runShow(ctx, FORMAT, words); }

#define ACTION_ENTRY(T, NAME, KIND, ARG, REG) \
    ACTION_CAT(ACTION_ENTRY_, KIND)(T, NAME, KIND, ARG, REG)

// A traversal registers its _HELPER, which dispatches into the next registry
// and so matches TraversalFn; the other kinds register their handler directly.
#define ACTION_ENTRY_FN_0(NAME) NAME##_FN
#define ACTION_ENTRY_FN_1(NAME) NAME##_FN
#define ACTION_ENTRY_FN_2(NAME) NAME##_HELPER
#define ACTION_ENTRY_FN_3(NAME) NAME##_FN

// A show names the format it renders, in REG's slot; every other kind renders none.
#define ACTION_FORMAT_0(REG) std::string_view{},
#define ACTION_FORMAT_1(REG) std::string_view{},
#define ACTION_FORMAT_2(REG) std::string_view{},
#define ACTION_FORMAT_3(FORMAT) std::string_view{FORMAT},
#define ACTION_FORMAT_ENTRY(T, NAME, KIND, ARG, REG) ACTION_CAT(ACTION_FORMAT_, KIND)(REG)

#define ACTION_ENTRY_TYPE(T, NAME, KIND, ARG, REG) \
    , &ACTION_HANDLERS(ACTION_GET_NAME(T))::ACTION_CAT(ACTION_ENTRY_FN_, KIND)(NAME)

/**
 * @brief Expands one action registry from a single ACTION_LIST.
 *
 * Opens and closes namespace action itself, like DEFINE_CONFIG_REGISTRY does
 * for namespace config: a macro's body expands at its call site's scope, not
 * its definition's, so a caller outside namespace action would otherwise
 * declare NAME and friends at whatever scope it sits in instead.
 */
#define DEFINE_ACTION_REGISTRY(NAME, TYPE, LIST) \
    namespace action { \
    enum class NAME { LIST(ACTION_ENUM_ENTRY, NAME) COUNT }; \
    namespace NAME##Handlers { \
        LIST(ACTION_ENTRY, TYPE) \
    } \
    inline constexpr uint32_t NAME##Hashes[] = \
    { LIST(ACTION_HASH_ENTRY, NAME) utils::tokenHash("COUNT") }; \
    inline constexpr std::string_view NAME##Formats[] = \
    { LIST(ACTION_FORMAT_ENTRY, NAME) std::string_view{} }; \
    constexpr std::string_view showFormat(NAME entry) \
    { return NAME##Formats[static_cast<std::size_t>(entry)]; } \
    template <> \
    struct HashActionRegistry<NAME> \
    { static constexpr decltype(NAME##Hashes)& hashes = NAME##Hashes; }; \
    struct NAME##Registry : public ActionRegistry<NAME, TYPE, \
        ACTION_STRIP_LEADING_COMMA(LIST(ACTION_ENTRY_TYPE, (TYPE, NAME)))> {}; \
    template <> \
    struct ActionRegistryOf<NAME> { using type = NAME##Registry; }; \
    }

// FUNCTION CREATION

namespace action
{
/// @brief Recovers an action handler's parameter and return types from its function-pointer type, for DEFINE_ACTION.
template <typename T>
struct FnTraits;

template <typename T>
struct FnTraits<void(*)(T&)>
    { using Ret = void; using T1 = T&; using T2 = void; using T3 = void; };
template <typename T, typename Arg>
struct FnTraits<void(*)(T&, Arg&)>
    { using Ret = void; using T1 = T&; using T2 = Arg&; using T3 = void; };
template <typename R, typename T, typename Arg>
struct FnTraits<R(*)(std::span<cli::Token*>&, T&, Arg&)>
    { using Ret = R; using T1 = std::span<cli::Token*>&; using T2 = T&; using T3 = Arg&; };
}

#define ACTION_FN_GLUE(A, B) A B
#define ACTION_VA_INVOKE(MACRO, ARGS) ACTION_FN_GLUE(MACRO, ARGS)

#define ACTION_GET_MACRO(_1, _2, _3, NAME, ...) NAME

#define ACTION_EXPAND(X) X

#define ACTION_DISPATCH_1(FUNC_NAME, TYPE, V1) \
    static_assert(std::is_void_v<typename action::FnTraits<TYPE>::T2>); \
    void FUNC_NAME( \
        typename action::FnTraits<TYPE>::T1 V1)

#define ACTION_DISPATCH_2(FUNC_NAME, TYPE, V1, V2) \
    static_assert(std::is_void_v<typename action::FnTraits<TYPE>::T3>); \
    void FUNC_NAME( \
        typename action::FnTraits<TYPE>::T1 V1, \
        typename action::FnTraits<TYPE>::T2 V2)

#define ACTION_DISPATCH_3(FUNC_NAME, TYPE, V1, V2, V3) \
    typename action::FnTraits<TYPE>::Ret FUNC_NAME( \
        typename action::FnTraits<TYPE>::T1 V1, \
        typename action::FnTraits<TYPE>::T2 V2, \
        typename action::FnTraits<TYPE>::T3 V3)

/**
 * @brief Declares an action handler's signature, dispatched by how many of @p ... are given.
 *
 * The handler's actual parameter and return types come from `FnTraits<decltype(&REG##Handlers::NAME##_FN)>`,
 * which @ref DEFINE_ACTION_REGISTRY already fixed from the action's kind (`ACTION_ENTRY_0`..`_3`); this macro
 * only supplies the function name and the parameter names the definition uses.
 *
 * @param REG  Action registry the entry belongs to.
 * @param NAME Entry name within that registry.
 * @param ...  Parameter names for the generated signature, one per non-void `FnTraits` slot.
 */
#define DEFINE_ACTION(REG, NAME, ...) \
    ACTION_EXPAND(ACTION_VA_INVOKE( \
        ACTION_EXPAND(ACTION_GET_MACRO(__VA_ARGS__, ACTION_DISPATCH_3, ACTION_DISPATCH_2, ACTION_DISPATCH_1)), \
        (action::REG##Handlers::NAME##_FN, ACTION_EXPAND(decltype(&action::REG##Handlers::NAME##_FN)), __VA_ARGS__) \
    ))

#endif // ACTION_BUILDER_HPP
