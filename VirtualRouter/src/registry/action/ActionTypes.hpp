/**
 * @file ActionTypes.hpp
 * @brief Entry types for an action group: terminal actions and traversal steps.
 * @ingroup ACTION
 *
 * No FieldTuple, no defaults, no applier/validator holders -- an action entry
 * has nothing to store between invocations. TYPE's own fork (plain value vs.
 * another registry) becomes a fork in the entry itself: Action ends the walk,
 * Traversal moves it.
 */

#ifndef ACTION_TYPES_HPP
#define ACTION_TYPES_HPP

#include <concepts>

namespace action
{
// FORWARD DECLARATIONS

template <typename...>
class RegistryDatabase;

// TYPE ALIASES
template <typename T>
using ActionFn = void (*)(T&);
template <typename R, typename T>
using TraversalFn = R (*)(T&);

// FIELD FLAG TAGS

/**
 * @brief Base flag type that marks a field as an action.
 *
 * Types derived from `ActionFlag` satisfy the @ref IsAction concept.
 */
struct ActionFlag {};

/**
 * @brief Base flag type that marks a field as a traversal..
 *
 * Types derived from `TraversalFlag` satisfy the @ref IsTraversal concept.
 */
struct TraversalFlag {};

// FIELD CONCEPTS

/**
 * @brief Satisfied by action fields.
 *
 * Implies derivation from `Action`.
 *
 * @tparam T  Type to test.
 */
template <typename T>
concept IsAction = std::derived_from<T, ActionFlag>;

/**
 * @brief Satisfied by traversals.
 *
 * Implies derivation from `Traversal`.
 *
 * @tparam T  Type to test.
 */
template <typename T>
concept IsTraversal = std::derived_from<T, TraversalFlag>;


/**
 * @brief A terminal action entry: runs Fn against whatever the walk resolved to.
 * @tparam T  The type Fn runs against.
 * @tparam Fn Free-function pointer; `run` forwards its own extra args to it.
 */
template <typename T, auto Fn>
    requires std::is_same_v<decltype(Fn), ActionFn<T>>
class Action : public ActionFlag
{
public:
    using type = T;

    static void run(T& ctx) { Fn(ctx); }
};

/**
 * @brief A traversal entry: resolves a new item, runs nothing itself.
 *
 * @tparam R The resolved item type.
 * @tparam T The type Fn runs against.
 * @tparam Fn   `Into*(*)(From&, Args...)`; null means not found, not an error.
 */
template <typename T, typename R, auto Fn>
class Traversal : public TraversalFlag
{
public:
    using type = T;
    using into = R;

    static R* resolve(T& ctx) { return Fn(ctx); }
};
}

#endif // ACTION_TYPES_HPP
