/**
 * @file PrivilegedActions.h
 * @brief Actions bound from the PrivilegedExec grammar: `show running-config`, `show version`, `write`.
 * @ingroup ACTION
 *
 * Runs against @c cli::Context, the same type @ref cli::execution::Executor
 * itself operates on: `terminal` reaches the session's console for output,
 * `terminal.engine.global` reaches the live @c config::GlobalRegistry the
 * serializer walks. Neither action reads anything off its own command line,
 * so both are SIMPLE_ACTION entries -- no extra argument. A SHOW_ACTION needs
 * no handler of its own: it runs @ref action::runShow on its format.
 */

#ifndef ACTION_PRIVILEGED_ACTIONS_HPP
#define ACTION_PRIVILEGED_ACTIONS_HPP

#include "registry/action/ActionBuilder.hpp"
#include "cli/modes/Context.hpp"
#include "registry/action/global/ShowRun.h"

#define PRIV_EXEC_ACTION_LIST(X, T) \
    SIMPLE_ACTION(X, T, SHOW_RUNNING_CONFIG) \
    SHOW_ACTION(X, T, SHOW_VERSION, "version") \
    SIMPLE_ACTION(X, T, WRITE_TERMINAL) \
    SIMPLE_ACTION(X, T, WRITE_MEMORY) \
    SIMPLE_ACTION(X, T, WRITE_ERASE) \

DEFINE_ACTION_REGISTRY(PrivExec, cli::Context, PRIV_EXEC_ACTION_LIST)
#undef PRIV_EXEC_ACTION_LIST

#endif // ACTION_PRIVILEGED_ACTIONS_HPP
