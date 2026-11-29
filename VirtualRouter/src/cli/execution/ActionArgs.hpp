/**
 * @file ActionArgs.hpp
 * @brief Builds an action handler's Arg from the tokens that followed the action word.
 * @ingroup CLI_PARSER
 */

#ifndef CLI_ACTION_ARGS_HPP
#define CLI_ACTION_ARGS_HPP

#include <cstddef>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "cli/execution/TokenTranslation.hpp"
#include "cli/session/Token.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "types/EnumBitMap.hpp"
#include "utils/TypeTraits.hpp"

namespace cli::execution
{
template <typename C, typename = void>
inline constexpr bool actionCtxHasNegateV = false;
template <typename C>
inline constexpr bool actionCtxHasNegateV<C, std::void_t<decltype(std::declval<C&>().negate)>> = true;

template <typename C>
bool actionCtxNegate(const C& ctx)
{
    if constexpr (actionCtxHasNegateV<C>) return ctx.negate;
    else return false;
}

/**
 * @brief Writes one tuple member into an action's Arg, by runtime index.
 *
 * The action counterpart of @ref writeTupleMember, driven by
 * the action's own context type T rather than cli::Context. An enum member is
 * set by being named (the value rides the node); a bool member by being named
 * too, flipped by a `no` prefix; everything else is translated off the value
 * token, or the two tokens of a double-valued spelling.
 *
 * @param ctx The action's context.
 * @param staging Tuple being filled.
 * @param value Token naming the member, or carrying its value.
 * @param extra Second token of a two-token value, or null.
 * @return True if a member was written.
 */
template <typename C, typename Node>
bool writeActionTupleMember(const C& ctx, Node& staging, cli::Token* value, cli::Token* extra)
{
    const cli::tree::CommandNode& bound = value->node.node();

    return [&]<std::size_t... Is>(std::index_sequence<Is...>)
    {
        bool done = false;
        ([&]{
            if (bound.tupleMember() != Is) return;

            auto& elem = schema::tup::get<Is>(staging);
            using Elem = std::remove_cvref_t<decltype(elem)>;

            if (bound.hasTupleEnum())
            {
                if constexpr (std::is_enum_v<Elem>)
                {
                    elem = static_cast<Elem>(bound.tupleEnumIndex());
                    done = true;
                }
                return;
            }

            if constexpr (std::is_same_v<Elem, bool>)
            {
                elem = !actionCtxNegate(ctx);
                done = true;
            }
            else if constexpr (::utils::IsOptional<Elem>::value)
            {
                typename Elem::value_type v{};
                if (utils::setTupleElement(v, value, extra))
                {
                    elem = v;
                    done = true;
                }
            }
            else
            {
                done = utils::setTupleElement(elem, value, extra);
            }
        }(), ...);
        return done;
    }(std::make_index_sequence<schema::tup::sizeV<Node>>{});
}

/**
 * @brief Builds one tuple Arg from the tuple-member tokens on its line.
 *
 * Members the line did not name keep the tuple's default. Every named member is attempted: one that cannot be
 * translated does not stop or undo the others.
 *
 * @param ctx The action's context.
 * @param staging Tuple being filled.
 * @param members The line's tuple-member tokens.
 * @return False if any named member could not be written.
 */
template <typename C, typename Node>
bool fillActionTuple(const C& ctx, Node& staging, std::span<cli::Token*> members)
{
    bool filled = true;

    for (size_t i = 0; i < members.size(); )
    {
        cli::Token* extra = nullptr;
        if (i + 1 < members.size() &&
            members[i + 1]->node.node().tupleMember() == members[i]->node.node().tupleMember())
        {
            extra = members[i + 1];
        }

        if (!writeActionTupleMember(ctx, staging, members[i], extra))
            filled = false;

        i += extra ? 2 : 1;
    }

    return filled;
}

/**
 * @brief Fills a tuple-typed Arg from the tuple-member tokens on the line.
 *
 * The whole token span after the action word is consumed, because an action may spell several members of its one
 * tuple Arg (`range A.B.C.D cost 100` names two). Unlike a config field, they are collected here and filled in one go rather than staged across a block and committed
 * at its end. The result of the fill is ignored, so the action runs even when a member could not be translated.
 *
 * @param toks The rest of the line; consumed.
 * @param args Tuple Arg to fill.
 * @param ctx The action's context.
 */
template <typename Arg, typename C>
void resolveActionTupleArg(std::span<cli::Token*>& toks, Arg& args, C& ctx)
{
    std::vector<cli::Token*> members;
    members.reserve(toks.size());
    for (cli::Token* t : toks)
        if (t && t->tupChange()) members.push_back(t);

    if (!members.empty())
        fillActionTuple(ctx, args, members);

    toks = toks.subspan(toks.size());
}

/**
 * @brief Builds an EnumBitMap Arg from the flag tokens that name its bits.
 *
 * Mirrors @ref applyBitMapFlags: the flags are built from scratch rather than OR-ed into what the Arg
 * held, and a negated line sets none of them.
 *
 * @param toks The rest of the line, holding the flag tokens.
 * @param bits Bitmap Arg to build.
 * @param ctx The action's context.
 */
template <typename Arg, typename C>
void resolveActionBitMapArg(std::span<cli::Token*>& toks, Arg& bits, C& ctx)
{
    if (!actionCtxNegate(ctx))
    {
        for (cli::Token* t : toks)
            if (t && t->bitMapFlag())
                bits.set(static_cast<typename Arg::Enum>(t->node.node().regExt));
    }

    toks = toks.subspan(toks.size());
}

/**
 * @brief Resolves a non-tuple Arg out of the line's value tokens.
 *
 * A bool Arg is set by being named, so `no` is the whole of its spelling. Everything else scans for the token
 * carrying the value (the enum keyword naming the member, or the placeholder supplying its text). The scan runs from
 * the end because a double-valued Arg's type keyword (`GigabitEthernet`) is a bare P_NONE word, so the placeholder
 * behind it is the last pattern token and valueStart steps back to it, as
 * @ref utils::resolveKey does. @p toks is left advanced past what was read, so a Traversal sees only
 * the rest of the line.
 *
 * @param toks The rest of the line; advanced past what was read.
 * @param args Arg to resolve.
 * @param ctx The action's context.
 */
template <typename Arg, typename C>
void resolveActionValueArg(std::span<cli::Token*>& toks, Arg& args, C& ctx)
{
    if constexpr (std::is_same_v<bool, Arg>)
    {
        args = !actionCtxNegate(ctx);
        toks = toks.subspan(toks.size());
        return;
    }

    size_t found = toks.size();
    for (size_t i = toks.size(); i-- > 0; )
        if (toks[i] && (toks[i]->enumChange() || toks[i]->pattern != cli::P_NONE))
        { found = i; break; }

    if (found == toks.size())
    {
        toks = toks.subspan(toks.size());
        return;
    }

    cli::Token* value = toks[found];

    if constexpr (std::is_enum_v<Arg>)
    {
        if (value->node.node().hasEnumChange())
            args = static_cast<Arg>(value->node.node().regExt);
        else
            utils::takeValue(args, toks.subspan(found));
    }
    else
    {
        utils::takeValue(args, toks.subspan(utils::valueStart<Arg>(found)));
    }

    toks = toks.subspan(found + 1);
}

/// @brief Dispatches Arg resolution on the Arg's own shape.
template <typename Arg, typename C>
void resolveActionArg(std::span<cli::Token*>& toks, Arg& args, C& ctx)
{
    if constexpr (utils::IsTuple<Arg>::value)
        resolveActionTupleArg(toks, args, ctx);
    else if constexpr (types::isEnumBitMapV<Arg>)
        resolveActionBitMapArg(toks, args, ctx);
    else
        resolveActionValueArg(toks, args, ctx);
}
}

#endif // CLI_ACTION_ARGS_HPP
