/**
 * @file ActionExecutor.hpp
 * @brief Recovers an action's type from a CommandNode's regId and runs it.
 * @ingroup CLI_PARSER
 *
 * The action counterpart of @ref cli::execution::utils::visitBound. A node
 * bound through @c bindAction (TreeParser.cpp) carries the same packed regId
 * a config write does -- high bits the action-registry id, low bits the
 * entry index -- but resolved against @ref action::RegistryEntries rather
 * than @c config::RegistryEntries, and run through
 * @ref action::ActionRegistry::dispatch instead of a field accessor.
 *
 * Resolving an entry's Arg out of the line is @ref action::ActionRegistry's
 * job, not this file's: this only recovers the compile-time registry type
 * from the runtime regId, then hands off to @ref action::ActionRegistry::dispatch,
 * the same split @ref utils::visitBound keeps between resolving a field's
 * type and writing it.
 */

#ifndef CLI_ACTION_EXECUTOR_HPP
#define CLI_ACTION_EXECUTOR_HPP

#include <cstdint>

#include "registry/action/ActionTable.hpp" // pulls in ActionRegistry.hpp via ActionBuilder.hpp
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
 */
template <typename ENUM>
bool dispatchOne(uint16_t entry, cli::Context& ctx, std::span<cli::Token*> rest)
{
    if constexpr (action::hasActionRegistryV<ENUM>)
    {
        if (entry >= action::registrySlotsV<ENUM>) return false;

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
 * pairs the whole line before walking it -- @ref action::ActionRegistry::dispatch
 * pops that first word to find the entry, then resolves whatever Arg it
 * needs out of the remainder itself.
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
