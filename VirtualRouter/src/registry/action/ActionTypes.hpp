/**
 * @file ActionTypes.hpp
 * @brief Function-pointer signatures for an action group's entries.
 * @ingroup ACTION
 */

#ifndef ACTION_TYPES_HPP
#define ACTION_TYPES_HPP

#include <span>
#include "cli/session/Token.hpp"

namespace action
{
// FORWARD DECLARATIONS

template <typename...>
class RegistryDatabase;

// FUNCTION SIGNATURES

/// @brief A terminal action taking no extra argument.
template <typename T>
using SimpleActionFn = void (*)(T&);
/// @brief A terminal action taking the group's Arg type.
template <typename T, typename Arg>
using ComplexActionFn = void (*)(T&, Arg&);
/// @brief A traversal: resolves a new item and dispatches the rest of the line into it itself.
template <typename T, typename Arg>
using TraversalFn = void (*)(std::span<cli::Token*>&, T&, Arg&);
}

#endif // ACTION_TYPES_HPP
