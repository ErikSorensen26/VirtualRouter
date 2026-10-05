/**
 * @file ActionTypes.hpp
 * @brief Function-pointer signatures for an action group's entries.
 * @ingroup ACTION
 */

#ifndef ACTION_TYPES_HPP
#define ACTION_TYPES_HPP

#include <cstdint>
#include <span>
#include <vector>
#include "cli/session/Token.hpp"

namespace action
{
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

// ARG TYPES

/// @brief The `show` hashes on a show action's line, in typed order; its whole Arg or one tuple member.
struct ShowHashes : std::vector<uint32_t> {};
}

#endif // ACTION_TYPES_HPP
