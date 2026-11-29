/**
 * @file ActionTypes.hpp
 * @brief Function-pointer signatures for an action group's entries.
 * @ingroup ACTION
 */

#ifndef ACTION_TYPES_HPP
#define ACTION_TYPES_HPP

#include <cstdint>
#include <span>
#include <string>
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
}

#endif // ACTION_TYPES_HPP
