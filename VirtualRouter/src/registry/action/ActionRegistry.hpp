/**
 * @file ActionRegistry.hpp
 * @brief Base type for a group of action entries, indexed by an enum.
 * @ingroup ACTION
 */

/**
 * @defgroup ACTION Action Registry
 * @brief Commands that run code instead of writing a config field: show, write and other one-shot actions.
 */

#ifndef ACTION_REGISTRY_HPP
#define ACTION_REGISTRY_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "registry/action/ActionTypes.hpp"
#include "registry/action/ActionTraits.hpp"
#include "utils/TokenHash.hpp"
#include "registry/TupleSchema.hpp"
#include "types/EnumBitMap.hpp"
#include "cli/execution/ExecutorUtils.hpp"

namespace action
{
/**
 * @brief Empty base tag that identifies a type as a `ActionRegistry` specialization.
 *
 * All `ActionRegistry<ENUM, T, Entries...>` instances inherit from this struct
 * so that the `IsActionRegistry` concept can detect them without depending on
 * the full template parameter list.
 */
struct ActionRegistryFlag {};

/// @brief True for any ActionRegistry specialization, detected through ActionRegistryFlag.
template <typename T>
concept IsActionRegistry =
    std::derived_from<T, ActionRegistryFlag>;

/**
 * @brief Recovers an entry's Arg type from its function-pointer shape.
 *
 * EntryAt has the entry's function pointer but not its Arg -- that type
 * only exists as the second parameter of a ComplexActionFn; a SimpleActionFn
 * has no Arg and never reaches this. The partial specialization below
 * matches that shape and pulls Arg back out.
 *
 * @tparam Fn The entry's function-pointer type, as returned by EntryAt<i>.
 */
template <typename Fn>
struct ActionEntryArg;

/// @brief Matches a ComplexActionFn<T, Arg>.
template <typename T, typename Arg>
struct ActionEntryArg<void (*)(T&, Arg&)>
{
    using type = Arg;
};

namespace detail
{
template <typename C, typename = void>
inline constexpr bool ctxHasNegateV = false;
template <typename C>
inline constexpr bool ctxHasNegateV<C, std::void_t<decltype(std::declval<C&>().negate)>> = true;

template <typename C>
bool ctxNegate(const C& ctx)
{
    if constexpr (ctxHasNegateV<C>) return ctx.negate;
    else return false;
}

/// @brief The literal std::tuple behind an action Arg, schema or bare.
template <typename Node>
using ArgTupleBase = config::TupleBaseOf<Node>;

/**
 * @brief Writes one tuple member into an action's Arg, by runtime index.
 *
 * The action counterpart of @ref cli::execution::writeTupleMember, driven by
 * the action's own context type T rather than cli::Context. An enum member is
 * set by being named (the value rides the node); a bool member by being named
 * too, flipped by a `no` prefix; everything else is translated off the value
 * token, or the two tokens of a double-valued spelling.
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

            auto& elem = std::get<Is>(staging);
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

            if constexpr (std::is_same_v<Elem, std::span<const uint32_t>>)
            {
                // Filled from the line's keywords instead; see fillShowMembers.
                return;
            }
            else if constexpr (std::is_same_v<Elem, bool>)
            {
                elem = !ctxNegate(ctx);
                done = true;
            }
            else if constexpr (cli::execution::utils::isOptional<Elem>::value)
            {
                typename Elem::value_type v{};
                if constexpr (cli::execution::utils::DoubleValued<typename Elem::value_type>)
                {
                    if (cli::execution::utils::setDoubleTupleElement(v, value, extra))
                    {
                        elem = v;
                        done = true;
                    }
                }
                else if (cli::execution::utils::setTupleElement(v, value))
                {
                    elem = v;
                    done = true;
                }
            }
            else if constexpr (cli::execution::utils::DoubleValued<Elem>)
            {
                done = cli::execution::utils::setDoubleTupleElement(elem, value, extra);
            }
            else
            {
                done = cli::execution::utils::setTupleElement(elem, value);
            }
        }(), ...);
        return done;
    }(std::make_index_sequence<std::tuple_size_v<ArgTupleBase<Node>>>{});
}

/**
 * @brief Builds one tuple Arg from the tuple-member tokens on its line.
 *
 * Members the line did not name keep the tuple's default. A member that was
 * named but could not be translated fails the whole tuple, mirroring
 * @ref cli::execution::fillTuple's all-or-nothing rule.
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
}

/// @brief Appends the hash of every keyword in @p toks to @p out, in typed order, and every value with the keyword before it; the format's cmds pick among the hashes.
inline void collectShowHashes(std::span<cli::Token*> toks, std::vector<uint32_t>& out)
{
    std::transform(toks.begin(), toks.end(), std::back_inserter(out),
        [&](cli::Token* t) { return utils::tokenHash(t->value); });
}

/**
 * @brief A group of action entries sharing one enum.
 * @ingroup ACTION
 *
 * Given an entry (or a token naming one), it walks the action's own command line, the action word plus whatever
 * follows, extracting the entry's Arg. Unlike the Executor, an action's Arg is resolved out of the whole token span
 * rather than a single run, since an action command can spell several tuple members across one line; dispatch collects
 * them and fills the Arg before the handler runs.
 *
 * @tparam ENUM    Enum naming this group's entries, COUNT-terminated.
 * @tparam T       The type every entry's handler runs against.
 * @tparam Entries One handler function pointer per enum value: a SimpleActionFn<T> or ComplexActionFn<T,Arg>.
 */
template <typename ENUM, typename T, auto... Entries>
class ActionRegistry : public ActionRegistryFlag
{
public:
    static_assert(sizeof...(Entries) == static_cast<size_t>(ENUM::COUNT),
        "One entry per enum value, COUNT excluded.");

    using sub = ActionRegistry;
    using type = ENUM;
    using ctx = T;

    template <ENUM i>
    static constexpr auto EntryAt = actionEntryAt<static_cast<size_t>(i), Entries...>;

    /// @brief Runs a SimpleAction entry at @p i.
    template <ENUM i>
    static void dispatch(T& ctx)
    {
        constexpr auto fn = EntryAt<i>;
        static_assert(std::is_same_v<std::remove_const_t<decltype(fn)>, SimpleActionFn<T>>,
            "dispatch() with no Arg runs a SimpleAction entry; this one takes an Arg.");
        fn(ctx);
    }

    /**
     * @brief Pops the next token off @p toks, looks it up in this registry's hash table (see HashActionRegistry,
     * ActionBuilder.hpp), and runs the entry that matches, walking the rest of the line for its Arg.
     *
     * Used by a Traversal chaining into this registry, which has a token naming the entry but no resolved index.
     * @p toks must already be paired (@ref cli::execution::utils::pairDeferredTokens) and advanced past what the
     * traversal resolved.
     *
     * @return False if @p toks is empty or names no entry in this registry.
     */
    static bool dispatch(std::span<cli::Token*>& toks, T& ctx)
    {
        if (toks.empty() || !toks.front()) return false;

        const uint32_t nameHash = utils::tokenHash(toks.front()->value);
        toks = toks.subspan(1);

        auto& hashes = HashActionRegistry<ENUM>::hashes;
        bool ran = false;
        [&]<size_t... Is>(std::index_sequence<Is...>)
        {
            ((hashes[Is] == nameHash
                ? (dispatchWalk<static_cast<ENUM>(Is)>(toks, ctx), ran = true)
                : false), ...);
        }(std::make_index_sequence<sizeof...(Entries)>{});
        return ran;
    }

    /**
     * @brief Runs the entry @p entry names, given as a runtime index rather than a token to hash.
     *
     * The entry point @ref cli::execution::runAction uses: it already knows the entry from the CommandNode's packed
     * regId/enumIndex, so there is no word to hash. @p toks still starts at the action's own word, which is skipped.
     *
     * @return False if @p entry names no slot in this registry.
     */
    static bool dispatchIndexed(uint16_t entry, std::span<cli::Token*>& toks, T& ctx)
    {
        if (entry >= sizeof...(Entries)) return false;
        if (!toks.empty()) toks = toks.subspan(1);

        bool ran = false;
        [&]<size_t... Is>(std::index_sequence<Is...>)
        {
            ((entry == Is
                ? (dispatchWalk<static_cast<ENUM>(Is)>(toks, ctx), ran = true)
                : false), ...);
        }(std::make_index_sequence<sizeof...(Entries)>{});
        return ran;
    }

private:
    /**
     * @brief Runs the entry at @p i against whichever call shape it turns out to be, resolving its Arg out of @p toks.
     *
     * A SimpleAction takes no Arg and runs directly. A ComplexAction resolves its Arg from the whole remaining line
     * (a tuple collects its members wherever they sit, see @ref resolveTupleArg; a bitmap takes its flag run; every other
     * shape takes the value token or tokens) before the handler is called.
     */
    template <ENUM i>
    static void dispatchWalk(std::span<cli::Token*>& toks, T& ctx)
    {
        constexpr auto fn = EntryAt<i>;
        using Fn = std::remove_const_t<decltype(fn)>;

        if constexpr (std::is_same_v<Fn, SimpleActionFn<T>>)
        {
            fn(ctx);
        }
        else
        {
            using Arg = typename ActionEntryArg<Fn>::type;

            Arg args{};
            resolveArg<Arg>(toks, args, ctx);
            fn(ctx, args);
        }
    }

    /// @brief Dispatches Arg resolution on the Arg's own shape.
    template <typename Arg>
    static void resolveArg(std::span<cli::Token*>& toks, Arg& args, T& ctx)
    {
        if constexpr (std::is_same_v<Arg, std::vector<uint32_t>>)
            resolveShowArgs(toks, args);
        else if constexpr (cli::execution::utils::IsTuple<Arg>::value)
            resolveTupleArg(toks, args, ctx);
        else if constexpr (types::isEnumBitMapV<Arg>)
            resolveBitMapArg(toks, args, ctx);
        else
            resolveValueArg(toks, args, ctx);
    }

    /**
     * @brief Fills a tuple-typed Arg from the tuple-member tokens on the line.
     *
     * The whole token span after the action word is consumed, because an action may spell several members of its one
     * tuple Arg (`range A.B.C.D cost 100` names two). Unlike a config field, they are collected here and filled in one go
     * rather than staged across a block and committed at its end.
     */
    template <typename Arg>
    static void resolveTupleArg(std::span<cli::Token*>& toks, Arg& args, T& ctx)
    {
        std::vector<cli::Token*> members;
        members.reserve(toks.size());
        for (cli::Token* t : toks)
            if (t && t->tupChange()) members.push_back(t);

        if (!members.empty())
            action::detail::fillActionTuple(ctx, args, members);

        fillShowMembers(toks, args);

        toks = toks.subspan(toks.size());
    }

    /// @brief Fills a ShowHashes Arg from the keywords on the line; consumes the span like a tuple does.
    static void resolveShowArgs(std::span<cli::Token*>& toks, std::vector<uint32_t>& args)
    {
        collectShowHashes(toks, args);
        toks = toks.subspan(toks.size());
    }

    /// @brief Fills every ShowHashes member of a tuple Arg from the keywords on the line.
    template <typename Arg>
    static void fillShowMembers(std::span<cli::Token*> toks, Arg& args)
    {
        using Base = detail::ArgTupleBase<Arg>;
        [&]<size_t... Is>(std::index_sequence<Is...>)
        {
            ([&]{
                if constexpr (std::is_same_v<std::tuple_element_t<Is, Base>, std::vector<uint32_t>>)
                    collectShowHashes(toks, std::get<Is>(args));
            }(), ...);
        }(std::make_index_sequence<std::tuple_size_v<Base>>{});
    }

    /**
     * @brief Builds an EnumBitMap Arg from the flag tokens that name its bits.
     *
     * Mirrors @ref cli::execution::applyBitMapFlags: the flags are built from scratch rather than OR-ed into what the Arg
     * held, and a negated line sets none of them.
     */
    template <typename Arg>
    static void resolveBitMapArg(std::span<cli::Token*>& toks, Arg& bits, T& ctx)
    {
        if (!detail::ctxNegate(ctx))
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
     * behind it is the last pattern token and @ref setDoubleValue reads the two together, as
     * @ref cli::execution::utils::resolveKey does. @p toks is left advanced past what was read, so a Traversal sees only
     * the rest of the line.
     */
    template <typename Arg>
    static void resolveValueArg(std::span<cli::Token*>& toks, Arg& args, T& ctx)
    {
        if constexpr (std::is_same_v<bool, Arg>)
        {
            args = !detail::ctxNegate(ctx);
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
                cli::execution::utils::setValue(args, value);
        }
        else if constexpr (cli::execution::utils::DoubleValued<Arg>)
        {
            cli::Token* prev = found > 0 ? toks[found - 1] : nullptr;
            if (prev)
                cli::execution::utils::setDoubleValue(args, prev, value);
            else
                cli::execution::utils::setValue(args, value);
        }
        else
        {
            cli::execution::utils::setValue(args, value);
        }

        toks = toks.subspan(found + 1);
    }
};
}

#endif // ACTION_REGISTRY_HPP
