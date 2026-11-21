/**
 * @file PrivilegedActions.h
 * @brief Actions bound from the PrivilegedExec grammar: `write terminal`, `write memory`, `write erase`.
 * @ingroup ACTION
 */

#ifndef ACTION_PRIVILEGED_ACTIONS_HPP
#define ACTION_PRIVILEGED_ACTIONS_HPP

#include "registry/action/ActionBuilder.hpp"
#include "cli/modes/Context.hpp"

namespace action
{
/// @brief The PrivilegedExec grammar's entries; the order here is the order of their handlers below.
enum class PrivExec
{
    WRITE_TERMINAL,
    WRITE_MEMORY,
    WRITE_ERASE,
    COUNT
};

/// @brief One handler per @ref PrivExec entry.
namespace PrivExecHandlers
{
    void WRITE_TERMINAL_FN(cli::Context&);
    void WRITE_MEMORY_FN(cli::Context&);
    void WRITE_ERASE_FN(cli::Context&);
}

static_assert(refl::namesMatch<PrivExec, ^^PrivExecHandlers>(),
    "the PrivExec enum and its handlers namespace must name the same entries in the same order");

/// @brief Binds the PrivExec tag to the context its handlers take and the namespace holding them.
template <>
struct ActionGroup<PrivExec>
{
    using Context = cli::Context;
    static constexpr std::meta::info ns = ^^PrivExecHandlers;
};
}

#endif // ACTION_PRIVILEGED_ACTIONS_HPP
