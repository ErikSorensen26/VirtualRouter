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
#include "cli/execution/ExecutorUtils.hpp"
#include "cli/modes/Context.hpp"
#include "registry/config/RegistryIds.hpp"
#include "registry/config/ConfigTraits.hpp"
#include "registry/show/data/Context.hpp"
#include "registry/show/output/Renderer.h"
#include "utils/Any.hpp"
#include "registry/show/data/Statistic.hpp" // IWYU pragma: keep

namespace cli::execution
{
/**
 * @brief Renders @p formatHash against registry @p Registry's live scope, if that is the scope the line runs in.
 *
 * The show renders the stat of the scope's own object and nothing else: @p Registry matches only when ctx.ctxRegistry
 * names it and ctx.ctx is its object. It backs a show when its registry has a `ContextType` (a class with
 * a `[[= show::Statistic{}]]` member) whose stat is a show::IsStat; the live
 * context's type is checked before the cast.
 *
 * @tparam Registry The config registry being tried against ctx's live scope.
 * @param ctx        Execution context.
 * @param formatHash Hash of the show format name.
 * @param words      Hashes of the keywords typed from the show token on.
 * @param typedValues The values typed on the line, as typed.
 * @return True when Registry is ctx's scope and its stat served the format, which rendered; false otherwise.
 */
template <typename Registry>
bool tryShowOn(cli::Context& ctx, uint32_t formatHash, std::span<const uint32_t> words, std::span<const std::string> typedValues)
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
                    values.requireKnownNames();

                    return show::runShow(ctx, formatHash, values, words, typedValues);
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
 * @brief Renders the show format a "show" node names, against the stat of the scope the line runs in.
 *
 * One target: whatever registry ctx.ctxRegistry names, and that object's stat. Nothing searches or descends; a stat
 * that needs its children declares them as list props (vector, StatRefs or StatTraverse), and the format's `${...}` names decide
 * whether they are read. Defined in ShowExecutor.cpp because the body needs CliSession.h, which includes Executor.hpp
 * and so this header.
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
