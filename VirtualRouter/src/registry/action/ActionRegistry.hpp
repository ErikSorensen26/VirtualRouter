/**
 * @file ActionRegistry.hpp
 * @brief Base type for a group of action entries, indexed by an enum.
 * @ingroup ACTION
 */

/**
 * @defgroup ACTION Action Registry
 * @brief Commands that run code instead of writing a config field: write, clear and other one-shot actions.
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

#include "registry/action/ActionTraits.hpp"
#include "utils/TokenHash.hpp"
#include "utils/TypeTraits.hpp"
#include "utils/EnumMembers.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "types/EnumBitMap.hpp"
#include "cli/execution/ActionArgs.hpp"
#include "cli/session/Token.hpp"

namespace action
{
/** @brief Empty base tag shared by every ActionRegistry specialization. */
struct ActionRegistryFlag {};

/**
 * @brief Recovers an entry's Arg type from its function-pointer shape.
 *
 * EntryAt has the entry's function pointer but not its Arg, which exists only as the second parameter of a handler
 * that takes one. A @ref SimpleActionFn has no Arg and never reaches this; the specialization below matches the
 * two-parameter shape and pulls Arg back out.
 *
 * @tparam Fn The entry's function-pointer type, as returned by EntryAt<i>.
 */
template <typename Fn>
struct ActionEntryArg;

/// @brief Matches a handler taking an argument, `void (*)(T&, Arg&)`.
template <typename T, typename Arg>
struct ActionEntryArg<void (*)(T&, Arg&)>
{
    using type = Arg;
};

/**
 * @brief A group of action entries sharing one enum.
 * @ingroup ACTION
 *
 * Given an entry (or a token naming one), it walks the action's own command line, the action word plus whatever
 * follows, extracting the entry's Arg. Unlike the Executor, an action's Arg is resolved out of the whole token span
 * rather than a single run, since an action command can spell several tuple members across one line; dispatch collects
 * them and fills the Arg before the handler runs.
 *
 * @tparam ENUM    Enum naming this group's entries.
 * @tparam T       The type every entry's handler runs against.
 * @tparam Entries One handler function pointer per enum value: a SimpleActionFn<T> or a `void (*)(T&, Arg&)`.
 */
template <typename ENUM, typename T, auto... Entries>
class ActionRegistry : public ActionRegistryFlag
{
public:
    static_assert(sizeof...(Entries) == ::utils::enumCount<ENUM>(),
        "One entry per enum value.");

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
     * @param toks The paired tokens, starting at the entry's word.
     * @param ctx The action's context.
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
     * @param entry Entry index within this registry.
     * @param toks The paired tokens, starting at the action's word.
     * @param ctx The action's context.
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
     * A handler with no Arg runs directly. One that takes an Arg has it resolved from the whole remaining line
     * (a tuple collects its members wherever they sit, see @ref cli::execution::resolveActionTupleArg; a bitmap takes its flag run; every other
     * shape takes the value token or tokens) before the handler is called.
     *
     * @param toks The rest of the line the Arg is read from.
     * @param ctx The action's context.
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
            cli::execution::resolveActionArg<Arg>(toks, args, ctx);
            fn(ctx, args);
        }
    }
};
}

#endif // ACTION_REGISTRY_HPP
