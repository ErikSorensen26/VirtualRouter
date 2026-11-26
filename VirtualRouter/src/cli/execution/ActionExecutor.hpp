/**
 * @file ActionExecutor.hpp
 * @brief Recovers an action's type from a CommandNode's regId and runs it.
 * @ingroup CLI_PARSER
 */

#ifndef CLI_ACTION_EXECUTOR_HPP
#define CLI_ACTION_EXECUTOR_HPP

#include <cstdint>

#include "registry/action/ActionFieldResolver.hpp"
#include "command/tree/nodes/Command.h"
#include "cli/modes/Context.hpp"

namespace cli::execution
{
/**
 * @brief Runs whatever regId's entry index names within the registry @p ENUM,
 * once the type is known.
 *
 * The half of the lookup that needs a type -- ENUM comes from the registry
 * list walk in @ref runAction, so by the time this runs the cast is ordinary
 * compile-time code, the same shape @ref utils::visitOne uses for config
 * fields. @p entry is already resolved (from the CommandNode's packed
 * regId/enumIndex), so this calls @ref action::ActionRegistry::dispatchIndexed
 * rather than dispatch(): there is no word left to hash, only Arg left to
 * resolve out of whatever follows.
 *
 * @param entry Entry index within the registry.
 * @param ctx The action's context.
 * @param rest The action's word and the rest of the line.
 * @return False if the registry has no such action entry, else what the dispatch reported.
 */
template <typename ENUM>
bool dispatchOne(uint16_t entry, cli::Context& ctx, std::span<cli::Token*> rest)
{
    if constexpr (action::hasActionRegistryV<ENUM>)
    {
        if (entry >= action::actionSlotsV<ENUM>) return false;

        using Registry = action::ActionRegistryOfT<ENUM>;
        return Registry::dispatchIndexed(entry, rest, ctx);
    }
    else
    {
        return false;
    }
}

/**
 * @brief Runs the action a @ref tree::CommandNode binds, or false if it binds none.
 *
 * Mirrors @ref utils::visitBound: the node carries a runtime registry id and
 * entry index (packed into regId the same way a config binding is), and this
 * recovers the registry's ENUM type by walking @ref action::RegistryEntries
 * so @ref dispatchOne can run against it.
 *
 * @p rest is the action's own word plus everything left in the line, already
 * paired (@ref utils::pairDeferredTokens) the same way Executor::execute
 * pairs the whole line before walking it -- @ref action::ActionRegistry::dispatchIndexed
 * skips that first word, the entry already being known, then resolves whatever
 * Arg it needs out of the remainder itself.
 *
 * @param ctx Execution context.
 * @param n Node that may bind an action.
 * @param rest The action's word and the rest of the line, paired.
 * @return False if @p n binds no action or the dispatch failed.
 */
inline bool runAction(cli::Context& ctx, const tree::CommandNode& n, std::span<cli::Token*> rest)
{
    if (!n.hasAction()) return false;

    const uint16_t reg = n.fieldRegistryId();
    const uint16_t entry = static_cast<uint16_t>(n.enumIndex());

    bool ok = false;

    [&]<typename... Ts>(action::RegistryIdList<Ts...>)
    {
        uint16_t i = 0;
        ((reg == i++ ? (ok = dispatchOne<typename Ts::type>(entry, ctx, rest)) : false), ...);
    }(action::RegistryEntries{});

    return ok;
}
}

#endif // CLI_ACTION_EXECUTOR_HPP
