/**
 * @file ShowExecutor.hpp
 * @brief Renders the show format a "show" CommandNode names, against the caller's current scope.
 * @ingroup CLI_PARSER
 */

#ifndef CLI_SHOW_EXECUTOR_HPP
#define CLI_SHOW_EXECUTOR_HPP

#include <cstdint>
#include <span>

#include "command/tree/nodes/Command.h"
#include "cli/modes/Context.hpp"
#include "registry/config/ConfigTable.hpp"
#include "registry/config/ConfigTraits.hpp"
#include "registry/show/ShowContext.hpp"
#include "registry/show/ShowRenderer.h"
#include "utils/Any.hpp"

namespace cli::execution
{
/**
 * @brief Tries rendering @p formatHash against registry @p ENUM's live scope, if it backs a show at all.
 *
 * A show node carries no (registry, field) pair, so the live object comes from ctx.ctx/ctx.ctxRegistry, as
 * for a config write. ENUM backs a show only if its registry has a `ContextType` (a protocol class with a
 * `[[= show::Statistic{}]]` member, from DEFINE_CONFIG_REGISTRY_WITH_CONTEXT) whose stat is a show::IsStat; the live
 * context's type is checked before the cast. Formats name no C++ type, so Interpreter::render reads their
 * `${name}` expressions out of whatever ShowContext it is given.
 *
 * @tparam ENUM The config registry enum being tried against ctx's live scope.
 * @param ctx        Execution context.
 * @param formatHash Hash of the show format name.
 * @param words      Hashes of the show token and the words typed after it.
 * @return True when ENUM matched ctx's live scope and the format rendered; false otherwise.
 */
template <typename Registry>
bool tryShowOn(cli::Context& ctx, uint32_t formatHash, std::span<const uint32_t> words)
{
    if constexpr (config::hasFieldsV<Registry>)
    {
        if constexpr (requires { typename Registry::ContextType; })
        {
            using D = typename Registry::ContextType;

            if constexpr (show::HasStat<D>)
            {
                if constexpr (show::IsStat<show::StatType<D>>)
                {
                    if (!ctx.ctx) return false;
                    if (ctx.ctxRegistry != config::registryIdV<Registry>) return false;

                    Registry* registry = static_cast<Registry*>(ctx.ctx);

                    if (registry->context().type() != typeid(D*)) return false;
                    D* derived = ::utils::Any::cast<D*>(registry->context());
                    if (!derived) return false;

                    // Nothing to refresh first: the protocol publishes into its stat as its own state changes.
                    show::ShowContext values = show::ShowContext::ofStat(show::statOf(*derived));
                    action::runShow(ctx, formatHash, values, words);
                    return true;
                }
                else
                {
                    return false;
                }
            }
            else
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }
    else
    {
        return false;
    }
}

/**
 * @brief Renders the show format a "show" node names, against the caller's current scope.
 *
 * Walks config::RegistryEntries trying @ref tryShowOn against each registry until one matches ctx's live
 * scope and names a real stat. A further protocol needs only the same two declarations as Eigrp
 * (a `[[= show::Statistic{}]]` member and DEFINE_CONFIG_REGISTRY_WITH_CONTEXT) to reach this path.
 * Defined in ShowExecutor.cpp because the body needs CliSession.h, which includes Executor.hpp and so
 * this header.
 *
 * @param ctx   Execution context whose live scope supplies the registry.
 * @param n     The "show" node; carries only the format name hash.
 * @param words Hashes of the show token and the words typed after it.
 * @return True if the format rendered.
 */
bool handleShow(cli::Context& ctx, const tree::CommandNode& n, std::span<const uint32_t> words);
}

#endif // CLI_SHOW_EXECUTOR_HPP
