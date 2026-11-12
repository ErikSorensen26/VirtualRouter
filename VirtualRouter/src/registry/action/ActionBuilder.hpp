/**
 * @file ActionBuilder.hpp
 * @brief What an action registry declares by hand, and the reflection that derives everything else.
 * @ingroup ACTION
 */

#ifndef ACTION_BUILDER_HPP
#define ACTION_BUILDER_HPP

#include "registry/action/ActionRegistry.hpp" // IWYU pragma: keep
#include "registry/action/ActionTraits.hpp" // IWYU pragma: keep
#include "registry/action/Reflection.hpp" // IWYU pragma: keep
#include "utils/TokenHash.hpp" // IWYU pragma: keep

#include <cstddef>
#include <string_view>
#include <utility>

namespace action
{
namespace refl
{
/// @brief Builds the ActionRegistry whose entries are @p NS's handlers, in declaration order.
template <typename ENUM, typename T, std::meta::info NS, std::size_t... Is>
auto registryFor(std::index_sequence<Is...>)
    -> ActionRegistry<ENUM, T, handlerAt<NS, Is>()...>;

/// @brief The ActionRegistry type dispatching to the handlers declared in @p NS.
template <typename ENUM, typename T, std::meta::info NS>
using RegistryFor = decltype(registryFor<ENUM, T, NS>(std::make_index_sequence<handlerCount<NS>()>{}));
} // namespace refl

/// @brief The entry-name hashes of @p ENUM's registry, reflected off its handlers namespace.
template <typename ENUM>
struct HashActionRegistry
{
    static constexpr auto& hashes = refl::hashesOf<ActionGroup<ENUM>::ns>;
};

/// @brief The ActionRegistry holding @p ENUM's entries, reflected off its handlers namespace.
template <typename ENUM>
struct ActionRegistryOf
{
    using type = refl::RegistryFor<ENUM, typename ActionGroup<ENUM>::Context, ActionGroup<ENUM>::ns>;
};

/// @brief The show format entry @p entry of @p TAG's registry renders; empty when it renders none.
template <typename TAG>
constexpr std::string_view showFormatAt(std::size_t entry)
{
    return refl::formatsOf<ActionGroup<TAG>::ns>[entry];
}

/// @brief The show format entry @p entry renders; empty when it renders none.
template <typename ENUM>
constexpr std::string_view showFormat(ENUM entry)
{
    return showFormatAt<ENUM>(static_cast<std::size_t>(entry));
}
} // namespace action

#define ACTION_TAIL(first, ...) __VA_ARGS__
#define ACTION_STRIP_LEADING_COMMA(...) ACTION_TAIL(__VA_ARGS__)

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
 * The handler's actual parameter and return types come from @c FnTraits over its declared signature, which the
 * handlers namespace already fixed; this macro only supplies the function name and the parameter names the
 * definition uses.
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
