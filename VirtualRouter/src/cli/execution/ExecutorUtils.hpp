/**
 * @file ExecutorUtils.hpp
 * @brief Registry dispatch for the executor: the runtime id a node carries, back to a typed field.
 * @ingroup CLI_PARSER
 */

#ifndef EXECUTOR_UTILS_HPP
#define EXECUTOR_UTILS_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "cli/execution/TokenTranslation.hpp"
#include "cli/modes/Context.hpp"
#include "cli/modes/Mode.hpp"
#include "cli/session/Token.hpp"
#include "cli/session/TreeNavigator.hpp"
#include "registry/config/ConfigFieldResolver.hpp"

/**
 * @namespace cli::execution::utils
 * @brief Token-to-field helpers for CLI command handlers.
 *
 * The value side -- reading a token into a typed value, and applying
 * negate/default semantics to a field -- is @ref TokenTranslation.hpp. What
 * remains here is @ref visitBound and the line handling around it: turning the
 * runtime registry and field ids a @ref cli::tree::CommandNode carries back
 * into a typed accessor, and pairing a deferred word with its resolver.
 *
 * Everything here is stateless and header-only: a field's type is known only
 * through the templates, so there is nothing to instantiate ahead of a call.
 */
namespace cli::execution::utils
{

/**
 * @brief Extends a value run over a repeat binding of the same field slot.
 *
 * A two-word value binds twice (`GigabitEthernet` names the field from the type node, `1` again from the
 * number below) with the same regId and regExt, so the second token is the rest of this command and
 * @ref runEnd must not end the run there. Only one extra token is taken, so a genuinely repeated command
 * is not swallowed.
 *
 * @param toks  The line's tokens.
 * @param start Index of the run's first token.
 * @param end   Index one past the run as @ref runEnd found it.
 * @return The extended end index.
 */
inline size_t nextSegment(std::span<Token*> toks, size_t start, size_t end)
{
    if (end >= toks.size() || end != start + 1) return end;

    const Token* headTok = toks[start];
    const Token* nextTok = toks[end];

    if (!nextTok || !headTok || !nextTok->hasNode()) return end;

    const tree::CommandNode& head = headTok->node.node();
    const tree::CommandNode& next = nextTok->node.node();

    if (head.regId != next.regId || head.regExt != next.regExt) return end;

    return end + 1;
}

/**
 * @brief Points a deferred token at whichever of it or its resolver is the more complete command.
 *
 * A deferred word and its resolver are two halves of one command split across the line (`area 5` holds
 * the key, the `<cr>` or literal names the value). Config, enum, pattern and value are checked
 * independently: a side that alone carries one contributes it, and where both carry it they must agree.
 * Token::node is a cursor at one existing node, never a synthesis, so the merge works only when one side is a
 * strict superset of the other; any disagreement refuses it rather than guess.
 *
 * A resolver that carries `traverse_all` also marks @p tok, so a show that traverses an owned list covers every entry of
 * it instead of only the default one (see Executor::handleTraverse).
 *
 * @param tok The deferred token.
 * @param r   Its candidate resolver.
 * @return True when @p tok now stands for both, so the caller must not also walk @p r.
 */
inline bool mergeDeferredResolver(Token& tok, Token& r)
{
    const tree::CommandNode& d = tok.node.node();
    const tree::CommandNode& rn = r.node.node();

    // config: the bound field itself.
    const bool dHasConfig = d.hasConfig();
    const bool rHasConfig = rn.hasConfig();
    if (dHasConfig && rHasConfig && d.regId != rn.regId) return false;

    // enum: which member the field is set to, meaningless without config.
    const bool dHasEnum = d.hasEnumChange();
    const bool rHasEnum = rn.hasEnumChange();
    if (dHasEnum && rHasEnum && d.regExt != rn.regExt) return false;

    // pattern: the placeholder class a matched word belongs to.
    const Pattern dPattern = tok.pattern;
    const Pattern rPattern = r.pattern;
    const bool dHasPattern = dPattern != P_NONE;
    const bool rHasPattern = rPattern != P_NONE;
    if (dHasPattern && rHasPattern && dPattern != rPattern) return false;

    if (rHasConfig && !dHasConfig)
        tok.node = r.node;
    if (rHasEnum && !dHasEnum)
        tok.enumIdx = r.enumIdx;
    if (rHasPattern && !dHasPattern)
    {
        tok.pattern = r.pattern;
        tok.value = r.value;
    }

    if (rn.hasTraverseAll())
        tok.traverseAll = true;

    tok.nodeIdx = r.nodeIdx;

    return true;
}

/**
 * @brief Pairs every deferred token in @p tokens with its resolver, and
 * returns the line rebuilt so each command indexes through a single token.
 *
 * The pre-pass @ref cli::execution::Executor::execute runs before grouping a
 * line by scope: a deferred word (`area 5`) and the resolver that eventually
 * names its field can appear in either order and anywhere else on the line,
 * so both halves have to be found and merged (see @ref mergeDeferredResolver)
 * before anything downstream can treat a token's position as meaningful.
 *
 * Kept here rather than as a method so @ref action::ActionRegistry::dispatch
 * can run the same pairing over an action's own remaining tokens -- an
 * action's Arg is resolved the same way a config field's value is, deferred
 * words included, and duplicating this pass beside it would let the two
 * silently drift apart.
 */
inline std::vector<Token*> pairDeferredTokens(std::span<Token> tokens)
{
    std::vector<Token*> toks;
    toks.reserve(tokens.size());

    std::vector<bool> resolverClaimed(tokens.size(), false);

    for (size_t i = 0; i < tokens.size(); i++)
    {
        Token& tok = tokens[i];

        if (tok.deferred()
            && (tok.registryFlagged() || tok.isTraverse() || tok.modeFlagged()
                || tok.bitMapFlag() || tok.tupChange()))
        {
            toks.push_back(&tok);

            const uint16_t deferKey = tok.node.node().deferKey();
            for (size_t x = tokens.size(); x-- > 0; )
            {
                Token& r = tokens[x];

                if (!resolverClaimed[x] && r.resolver() && r.node.node().deferKey() == deferKey)
                {
                    resolverClaimed[x] = true;
                    if (!mergeDeferredResolver(tok, r)) toks.push_back(&r);
                    break;
                }
            }
            continue;
        }

        if (tok.resolver()) continue;

        if (!tok.deferred())
        {
            toks.push_back(&tok);
            continue;
        }

        const uint16_t deferKey = tok.node.node().deferKey();
        for (size_t x = i + 1; x < tokens.size(); x++)
        {
            Token& r = tokens[x];
            if (resolverClaimed[x] || !r.resolver() || r.node.node().deferKey() != deferKey) continue;

            bool claimed = false;
            for (size_t y = i + 1; y < x; y++)
            {
                if (tokens[y].deferred() && tokens[y].node.node().deferKey() == deferKey)
                {
                    claimed = true;
                    break;
                }
            }
            if (claimed) break;

            resolverClaimed[x] = true;
            if (!mergeDeferredResolver(tok, r))
            {
                // Two different fields on one word: each writes its own.
                toks.push_back(&tok);
                toks.push_back(&r);
            }
            else
            {
                if (!r.node.node().hasConfig()
                    && !tok.registryFlagged() && !tok.isTraverse() && !tok.modeFlagged()
                    && !tok.bitMapFlag() && !tok.tupChange())
                    tok.deferredWrite = true;
                toks.push_back(&tok);
            }
            break;
        }
    }

    return toks;
}

/**
 * @brief End of the run starting at @p i, stopping before the next command.
 *
 * A line is a sequence of runs, each one command and the tokens that feed it.
 * The run ends at whatever begins another: a token matching @p head, a token
 * that binds a field, one resolving a deferred key, or one that renders a show
 * format. Everything before that is argument text belonging to the command at @p i.
 *
 * @p head is what makes the same walk serve every caller -- it is the member
 * predicate naming the kind of run being scanned, as @c Token::modeFlagged is
 * for a mode change. The other stops are common to all of them, since any
 * bound token is a new command whatever kind this run was.
 *
 * @return Index one past the run, or toks.size() when it reaches the end.
 */
template <typename Pred>
size_t nextBound(std::span<Token*> toks, size_t i, Pred head)
{
    for (++i; i < toks.size(); ++i)
        if (toks[i] && ((toks[i]->*head)() || toks[i]->hasNode() || toks[i]->resolver() || toks[i]->isShow())) break;

    return i;
}

/**
 * @brief Visits one field of one registry, once the type is known.
 *
 * The half of the lookup that needs a type. @p Registry comes from the list
 * walk, so the cast and the visit are ordinary compile-time code by the time
 * they run; the runtime id never appears past this point.
 *
 * A registry with no fields of its own refuses rather than failing to compile.
 * A templated registry -- PrefixListRegistry<P> is one per family -- has no
 * single type for the void* to be cast back to, and it still holds an id and
 * its slots, so the alternative is a hole in a lookup the caller is entitled to
 * make blindly.
 *
 * Every registry is reached through the scope the mode is standing in, Global
 * included: the tag check below confines a command to the registry its mode
 * holds, and nothing is exempt from it. A command naming a scope it is not in
 * reaches it by rescoping to it, which is a move the line makes rather than an
 * address it is handed.
 */
template <typename Registry, typename Fn>
bool visitOne(cli::Context& ctx, uint16_t field, Fn& fn)
{
    if constexpr (config::hasFieldsV<Registry>)
    {
        if (field >= config::registrySlotsV<Registry>) return false;

        if (!ctx.ctx) return false;

        if (ctx.ctxRegistry != Context::NO_REGISTRY
            && ctx.ctxRegistry != config::registryIdV<Registry>)
            return false;

        static_cast<Registry*>(ctx.ctx)->visit(field, fn);
        return true;
    }
    else
    {
        return false;
    }
}

/**
 * @brief Collapses a deferred owned-list traverse: default-constructs the key,
 * emplaces, and rescopes ctx onto it.
 *
 * Called by visitBound() when ctx carries a pending field left by an earlier
 * traverse that named no key -- see handleTraverse()'s IsOwnedListField
 * branch, which stays on the parent registry and records the field instead
 * of emplacing immediately. Resolving a field or descending further always
 * needs a concrete instance, so this runs the deferred emplaceBack() on
 * first such use rather than never, if the line never asked for one.
 *
 * @param ctx   Context whose ctx/ctxRegistry still point at the parent
 *              registry that owns the pending field.
 * Defined in ExecutorUtils.cpp rather than here: its body walks every registry
 * in the id list, so an inline definition would instantiate all of their field
 * visitors -- a couple of seconds and a gigabyte of compiler memory, in every
 * translation unit that includes this header and never calls it.
 *
 * @param field Enum index of the pending field within that registry.
 * @return False when the default-constructed key was rejected by the field's
 *         validator; ctx is left unrescoped (still pointing at the parent)
 *         rather than at a null entry, so the caller must not dereference
 *         ctx.ctx expecting the child registry.
 */
bool collapsePendingField(cli::Context& ctx, uint8_t field);

/**
 * @brief Calls @p fn with the accessor for the field @p n binds.
 *
 * The registry comes from the node, not the context: ctx is a bare void* with
 * no tag, and regId already carries the id the tree bound the field
 * through. Recovering the type from that id is the one thing the pointer
 * cannot do for itself -- visit already takes the field index at runtime, so
 * the registry is the only dimension left to resolve.
 *
 * It lives here rather than beside the registry list because the erasure is
 * the CLI's doing. The config layer never loses track of its own types; this
 * only exists to undo what execution did on the way in.
 *
 * @p fn is instantiated once per field of the named registry, so it must
 * compile against all of them -- an `if constexpr` on the field kind is the
 * usual shape, and kinds it does not handle should simply do nothing.
 */
template <typename Fn>
bool visitBound(cli::Context& ctx, const tree::CommandNode& n, Fn&& fn)
{
    if (!n.hasConfig() && !n.hasTraverse()) return false;

    const uint16_t reg = n.fieldRegistryId();
    if (reg >= config::registryCount) return false;

    const uint16_t field = n.enumIndex();

    if (ctx.pendingCtxField != Context::NO_FIELD && !collapsePendingField(ctx, ctx.pendingCtxField))
        return false;

    bool ok = false;
    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        using ENUM = typename Entry::type;
        if (config::registryIdV<ENUM> == reg)
            ok = visitOne<ENUM>(ctx, field, fn);
    });

    return ok;
}

/// @brief The mode a mode-change node enters.
inline CliMode modeOf(const tree::CommandNode& n)
{
    return static_cast<CliMode>(n.regExt);
}
}

#endif // EXECUTOR_UTILS_HPP
