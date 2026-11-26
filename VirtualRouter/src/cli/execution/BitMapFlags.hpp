/**
 * @file BitMapFlags.hpp
 * @brief Applies a command's flag list to one EnumBitMap field.
 * @ingroup CLI_PARSER
 */

#ifndef CLI_BIT_MAP_FLAGS_HPP
#define CLI_BIT_MAP_FLAGS_HPP

#include <span>
#include <type_traits>

#include <EnumBitMap.hpp>

#include "cli/execution/ExecutorUtils.hpp"
#include "cli/modes/Context.hpp"
#include "cli/session/Token.hpp"
#include "command/tree/nodes/Command.h"

namespace cli::execution
{

/**
 * @brief End of the run of bitmap flags at `i` that share one field.
 *
 * Unlike the general runEnd this cannot stop at the first bound token: every
 * flag in the run binds a field, since that is what makes it a flag. What ends
 * the run is a token binding a *different* field, or one that is not a flag.
 *
 * @param toks The line's tokens.
 * @param i Index of the run's first flag.
 * @return One past the last token of the run.
 */
inline size_t bitMapRunEnd(std::span<Token*> toks, size_t i)
{
    const uint32_t field = toks[i]->node.node().regId;

    for (++i; i < toks.size(); ++i)
        if (toks[i] && (!toks[i]->bitMapFlag() || toks[i]->node.node().regId != field)) break;

    return i;
}

/**
 * @brief Sets the members a run names on the bitmap field they share.
 *
 * Negate and default are handled first and for the run as a whole: `no eigrp
 * stub connected` clears the field rather than clearing the one bit, matching
 * how negation treats every other field.
 *
 * The run records the node that opened it as the writing command, since the run
 * is one command however many flags it spells. Recording a later flag instead
 * would name a node that cannot reproduce the rest of them.
 *
 * @param accessor The bitmap field.
 * @param ctx Execution context carrying the negate and default flags.
 * @param toks The run's flag tokens.
 * @return True once applied; false when the field is not a bitmap.
 */
template <typename Accessor>
bool applyBitMapFlags(Accessor accessor, cli::Context& ctx, std::span<Token*> toks)
{
    using Value = std::remove_cvref_t<typename Accessor::Field::type>;

    if constexpr (types::isEnumBitMapV<Value>)
    {
        if (utils::handleValueReset(accessor, ctx)) return true;

        Value bits;
        for (Token* t : toks)
            bits.set(static_cast<typename Value::Enum>(t->node.node().regExt));

        accessor.set(bits, toks.empty() ? config::NO_COMMAND_INDEX
                                        : toks.front()->node.nodeIndex());
        return true;
    }
    else
    {
        return false;
    }
}
}

#endif // CLI_BIT_MAP_FLAGS_HPP
