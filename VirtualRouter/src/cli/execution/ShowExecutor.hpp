/**
 * @file ShowExecutor.hpp
 * @brief Renders the show format a "show" CommandNode names, against the caller's current scope.
 * @ingroup CLI_PARSER
 */

#ifndef CLI_SHOW_EXECUTOR_HPP
#define CLI_SHOW_EXECUTOR_HPP

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "command/tree/nodes/Command.h"
#include "cli/modes/Context.hpp"

namespace cli::execution
{
/**
 * @brief Renders the show format a "show" node names, against the stat of the scope the line runs in.
 *
 * One target: whatever registry ctx.ctxRegistry names, and the stat its context saved when its owner was bound.
 * Nothing searches or descends; a stat that needs its children declares them as list props (vector, StatRefs or
 * StatTraverse), and the format's `${...}` names decide whether they are read.
 *
 * @param ctx   Execution context whose live scope supplies the registry.
 * @param n     The "show" node; carries only the format name hash.
 * @param words Hashes of the keywords typed from the show token on, in typed order.
 * @param typedValues The values typed on the line (an address, an interface, a name), as typed.
 * @param line        The line as typed, quoted back when its values are refused.
 * @return True if the format rendered, or a diagnostic was printed.
 */
bool handleShow(cli::Context& ctx, const tree::CommandNode& n, std::span<const uint32_t> words, std::span<const std::string> typedValues,
                std::string_view line = {});
}

#endif // CLI_SHOW_EXECUTOR_HPP
