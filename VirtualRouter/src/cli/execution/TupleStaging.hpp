/**
 * @file TupleStaging.hpp
 * @brief Collects the members of a tuple-valued field and writes them as one entry.
 * @ingroup CLI_PARSER
 *
 * Most commands write a single field, and @ref ExecutorUtils.hpp translates those
 * a token at a time. Tuple fields cannot work that way: `range A.B.C.D cost 100`
 * names two members of one list entry, and writing each as it is parsed would
 * insert two half-filled entries instead of one whole one.
 *
 * So the executor stages instead of writing. Each bound token carries its own
 * field and its index within that field's tuple (@ref cli::tree::CommandNode::tupleMember),
 * and nothing reaches the config until the line is done. At that point the members
 * are grouped by field, each group fills one default-constructed tuple, and the
 * result is inserted once. Members the line never named keep their defaults,
 * which is what makes `range A.B.C.D` and `range A.B.C.D cost 100` differ only
 * in the cost rather than in how many entries they leave behind.
 *
 * Staging is sequencing, not translation, which is why it lives apart from the
 * token-to-field helpers it calls into.
 */

#ifndef CLI_TUPLE_STAGING_HPP
#define CLI_TUPLE_STAGING_HPP

#include <algorithm>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

#include <EnumBitMap.hpp>

#include "cli/execution/ExecutorUtils.hpp"
#include "cli/session/Token.hpp"
#include "cli/modes/Context.hpp"
#include "cli/tree/nodes/Command.h"

namespace cli::execution
{

/**
 * @brief Writes one member into a staging tuple, by runtime index.
 *
 * std::get needs the index at compile time, so the runtime one is matched
 * against an expansion over the tuple's size and the branch that matches
 * does the write.
 */
template <typename Node>
bool writeTupleMember(cli::Context& ctx, Node& staging, Token* value, Token* extra)
{
    const uint16_t member = value->effectiveTupleMember();
    const bool isTupleEnum = value->node.node().hasTupleEnum();
    const uint16_t enumIdx = value->node.node().tupleEnumIndex();

    return [&]<std::size_t... Is>(std::index_sequence<Is...>)
    {
        bool done = false;
        ([&]{
            if (member != Is) return;

            auto& elem = std::get<Is>(staging);
            using Elem = std::remove_cvref_t<decltype(elem)>;

            if (isTupleEnum)
            {
                // A plain enum member is replaced outright -- one keyword
                // names the whole value. A bitmap member (BgpLocalAs::props
                // and its "no-prepend"/"replace-as"/"dual-as" flags) is
                // several independent keywords accumulating into one field,
                // the same "named means true" convention a bare bool member
                // already has, so the bit this node names is set (or cleared,
                // negated) rather than replacing every other bit already on.
                if constexpr (std::is_enum_v<Elem>)
                {
                    elem = static_cast<Elem>(enumIdx);
                    done = true;
                }
                else if constexpr (types::isEnumBitMapV<Elem>)
                {
                    const auto member_ = static_cast<typename Elem::Enum>(enumIdx);
                    if (ctx.negate) elem.clear(member_); else elem.set(member_);
                    done = true;
                }
                return;
            }

            if constexpr (std::is_same_v<Elem, bool> || config::IgnoredBool<Elem>)
            {
                elem = !ctx.negate;
                done = true;
            }
            // IGNOR(optional) (OspfNeighbor::cost and friends) is an
            // optional wrapped for compareTuple's sake, not a different
            // shape to write -- unwrapped the same way IgnoredBool already
            // is above, or translateValue would be asked to fill a whole
            // IgnoreCompare<std::optional<T>> from one token, which no
            // branch of it (nor plain std::optional<T>, for that matter)
            // has ever had a case for.
            else if constexpr (utils::IgnoredOptional<Elem>)
            {
                using Opt = utils::OptionalInsideT<Elem>;
                typename Opt::value_type v{};
                if constexpr (utils::DoubleValued<typename Opt::value_type>)
                {
                    if (utils::setDoubleTupleElement(v, value, extra))
                    {
                        elem = v;
                        done = true;
                    }
                }
                else if (utils::setTupleElement(v, value))
                {
                    elem = v;
                    done = true;
                }
            }
            else if constexpr (utils::DoubleValued<Elem>)
            {
                done = utils::setDoubleTupleElement(elem, value, extra);
            }
            else
            {
                done = utils::setTupleElement(elem, value);
            }
        }(), ...);
        return done;
    }(std::make_index_sequence<std::tuple_size_v<config::TupleBaseOf<Node>>>{});
}

/**
 * @brief Builds one tuple from a field's staged members.
 *
 * Members the line did not name keep the tuple's default. A member that was
 * named but could not be translated fails the whole tuple, because a partly
 * filled entry is worse than none: it would differ from the intended one in a
 * way nothing downstream can detect. Two members naming the same slot fails
 * it the same way, unless they are the adjacent two-word pair below --
 * ambiguous and concrete writes can land on one tuple from several places in
 * the grammar, and nothing upstream of here has checked they do not collide.
 */
template <typename Node>
bool fillTuple(cli::Context& ctx, Node& staging, std::span<Token*> members)
{
    bool filled = true;

    for (size_t i = 0; i < members.size(); )
    {
        // A member spelled with two words binds twice on the same slot, and the
        // second token is the rest of the value rather than another member --
        // but only for a plain (non-enum) member. A bitmap member's own
        // consecutive tokens sharing a slot ("no-prepend replace-as") are the
        // opposite: two independent flags, each with its own tupleEnumIndex(),
        // never a value continuation -- pairing them the same way would drop
        // the second flag's bit entirely (writeTupleMember never reads
        // `extra` for an enum member) and skip past its token unprocessed.
        Token* extra = nullptr;
        if (i + 1 < members.size() &&
            members[i + 1]->effectiveTupleMember() == members[i]->effectiveTupleMember() &&
            !members[i]->node.node().hasTupleEnum())
        {
            extra = members[i + 1];
        }
        else if (!members[i]->node.node().hasTupleEnum())
        {
            // Two plain (non-enum) tokens naming the same member with no
            // two-word pairing between them is a genuine collision -- there
            // is only one value to hold and both typed one. A bitmap
            // member's own repeats are not: each later flag sharing this
            // member is independently valid and gets its own writeTupleMember
            // call in its own iteration of this loop, never reaching here.
            for (size_t j = i + 1; j < members.size(); ++j)
                if (members[j]->effectiveTupleMember() == members[i]->effectiveTupleMember())
                    filled = false;
        }

        if (!writeTupleMember(ctx, staging, members[i], extra))
            filled = false;

        i += extra ? 2 : 1;
    }

    return filled;
}

/**
 * @brief The deepest member's own node, for recording which one to serialize from.
 *
 * A live field remembers one node as its commandIndex -- the provenance
 * CommandPathIndex::lookupByNode prefers over its first-seen tie-break (see
 * CommandPath.hpp) -- and serialization backtracks from it purely upward,
 * never descending into a branch the line never took. So it has to be
 * whichever staged member sits deepest: `distribute-list 1 in` records
 * `in`'s own node rather than `<1-199>`'s, so serializing backtracks
 * in -> distribute-list and never passes through -- let alone back down
 * into -- the `<interface>` branch `in` could have led to but did not; typing
 * `distribute-list 1 in ethernet 0` instead makes the two-word interface
 * value itself the deepest member, and backtracking from there naturally
 * passes through `in` and everything above it on the way up.
 */
inline Token* deepestMember(std::span<Token*> members)
{
    Token* deepest = members[0];
    size_t deepestDepth = 0;
    for (cli::tree::Command c = deepest->node; c; c = c.parent()) ++deepestDepth;

    for (size_t i = 1; i < members.size(); ++i)
    {
        size_t depth = 0;
        for (cli::tree::Command c = members[i]->node; c; c = c.parent()) ++depth;

        if (depth > deepestDepth) { deepest = members[i]; deepestDepth = depth; }
    }

    return deepest;
}

/**
 * @brief Fills one tuple from the members staged for a single field and writes it.
 *
 * Both tuple-carrying field kinds land here. They differ only in where the
 * tuple type comes from and how a finished tuple is stored -- a list field
 * inserts one entry among many, a value field holds exactly one -- so the
 * staging and filling above is shared and only the write is chosen per kind.
 */
inline bool commitOneTuple(cli::Context& ctx, std::span<Token*> members)
{
    // Every member in the span shares a field, so any of them identifies it.
    const tree::CommandNode probe{ .regId = members[0]->effectiveRegId() };
    const uint32_t provenance = deepestMember(members)->node.nodeIndex();

    bool ok = false;
    utils::visitBound(ctx, probe, [&](auto&& accessor)
    {
        using Visited = std::remove_cvref_t<decltype(accessor)>;

        if constexpr (requires { typename Visited::Field; })
        {
            using Field = typename Visited::Field;

            if constexpr (config::IsListField<Field>)
            {
                using Node = typename Field::element;

                if constexpr (utils::IsTuple<Node>::value)
                {
                    Node staging{};
                    if (fillTuple(ctx, staging, members))
                        ok = utils::setListEntry(accessor, ctx, staging, provenance);
                }
            }
            else if constexpr (config::IsValueField<Field>)
            {
                using Node = typename Field::type;

                if constexpr (utils::IsTuple<Node>::value)
                {
                    Node staging = accessor.hasValue() ? accessor.load() : Node{};
                    if (fillTuple(ctx, staging, members))
                        ok = utils::setValueEntry(accessor, ctx, staging, provenance);
                }
            }
        }
    });

    return ok;
}

/**
 * @brief Resolves every ambiguous tuple write in @p staged against a concrete
 * sibling of the same schema, so grouping by field can proceed uniformly.
 *
 * A "Schema::member" write names no field of its own -- it is grammar-valid
 * as long as some other write on the same line names a concrete field
 * storing that same schema, which is what actually decides the field. There
 * may be any number of each kind, in any mix, as long as at least one is
 * concrete: several ambiguous writes may share one concrete anchor (`range
 * A.B.C.D cost 100` naming both members through one anchor would be typical
 * shape), and several concrete writes of different fields cannot appear
 * alongside one ambiguous write with nothing to tell them apart -- that is
 * left to fillTuple's own duplicate-member check once grouped, along with
 * a line naming only ambiguous writes and no anchor at all.
 */
inline bool resolveAmbiguousTuples(std::vector<Token*>& staged)
{
    for (Token* tok : staged)
    {
        if (!tok->ambiguousTuple()) continue;

        const uint32_t schema = tok->node.node().ambiguousSchemaHash();
        uint32_t match = tree::CommandNode::REGISTRY_NONE;

        for (const Token* other : staged)
        {
            if (other->ambiguousTuple() || !other->tupChange()) continue;

            const uint32_t regId = other->effectiveRegId();
            if (config::tupleSchemaHashAt(config::RegistryEntries{},
                    static_cast<uint16_t>(regId >> tree::CommandNode::REGISTRY_FIELD_ENUM_BITS),
                    static_cast<uint16_t>(regId & tree::CommandNode::REGISTRY_FIELD_ENUM_MASK)) != schema)
                continue;

            match = regId;
            break;
        }

        if (match == tree::CommandNode::REGISTRY_NONE) return false;
        tok->resolvedRegId = match;
    }

    return true;
}

/**
 * @brief Writes each staged field's members as one list entry.
 *
 * Members of the same field are gathered into a single staging tuple and
 * inserted once. Anything not named on the line keeps the tuple's default,
 * which is what makes `range A.B.C.D` and `range A.B.C.D cost 100` differ
 * only in the cost rather than in how many entries they leave behind.
 */
inline bool commitTuples(cli::Context& ctx, std::vector<Token*>& staged)
{
    if (staged.empty()) return true;

    if (!resolveAmbiguousTuples(staged)) return false;

    // Grouped by field so each one commits once, and stable so a member spelled
    // with two words keeps the order its tokens arrived in.
    std::stable_sort(staged.begin(), staged.end(),
        [](const Token* a, const Token* b)
        { return a->effectiveRegId() < b->effectiveRegId(); });

    bool ok = true;

    for (size_t i = 0; i < staged.size(); )
    {
        const uint32_t field = staged[i]->effectiveRegId();

        size_t end = i;
        while (end < staged.size() && staged[end]->effectiveRegId() == field) ++end;

        if (!commitOneTuple(ctx, std::span<Token*>(staged).subspan(i, end - i)))
            ok = false;

        i = end;
    }

    return ok;
}
}

#endif // CLI_TUPLE_STAGING_HPP
