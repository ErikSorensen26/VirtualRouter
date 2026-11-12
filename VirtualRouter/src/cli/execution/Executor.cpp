/**
 * @file Executor.cpp
 * @brief Out-of-line definition of the executor's command handlers.
 */

#include "cli/execution/Executor.hpp"

#include <algorithm>
#include <ranges>

#include "cli/execution/ActionExecutor.hpp"
#include "cli/execution/BitMapFlags.hpp"
#include "cli/execution/ExecutorUtils.hpp"
#include "cli/execution/ShowExecutor.hpp"
#include "cli/execution/TupleStaging.hpp"
#include "cli/session/TreeNavigator.hpp"
#include "command/tree/nodes/Command.h"
#include "registry/config/ConfigFieldResolver.hpp"

namespace cli::execution
{

bool Executor::execute(std::span<Token> tokens)
{
        std::vector<Token*> staged;

        ctx.pendingCtxField = Context::NO_FIELD;

        RegistryScope scope(ctx);

        std::vector<Token*> toks = utils::pairDeferredTokens(tokens);

        orderByScope(toks);

        for (size_t i = 0; i < toks.size(); )
        {
            const size_t start = i;
            Token& tok = *toks[i];

            if (tok.modeFlagged())
            {
                if (!commitStaged(staged)) return false;

                i = utils::nextBound(toks, i, &Token::modeFlagged);

                if (!handleModeChange(std::span<Token*>(toks.data() + start, i - start),
                                      scope.release())) return false;
            }
            else if (tok.isTraverse())
            {
                if (!commitStaged(staged)) return false;

                i = utils::nextBound(toks, i, &Token::isTraverse);
                scope.arm();
                if (!handleTraverse(std::span<Token*>(toks.data() + start, i - start))) return false;
            }
            else if (tok.isShow())
            {
                if (!commitStaged(staged)) return false;

                i = utils::nextBound(toks, i, &Token::isShow);
                if (!handleShow(std::span<Token*>(toks.data() + start, i - start))) return false;
            }
            else if (tok.deferredWrite)
            {
                if (!commitStaged(staged)) return false;

                ++i;
                scope.arm();
                if (!handleTraverse(std::span<Token*>(toks.data() + start, i - start))) return false;
            }
            else if (tok.modeExit())
            {
                if (!commitStaged(staged)) return false;

                ++i;
                scope.disarm();
                if (!handleModeExit(toks[start])) return false;
            }
            else if (tok.tupChange())
            {
                ++i;
                staged.push_back(&tok);
            }
            else if (tok.bitMapFlag())
            {
                i = execution::bitMapRunEnd(toks, i);
                if (!handleBitMapFlags(std::span<Token*>(toks.data() + start, i - start))) return false;
            }
            else if (tok.hasNode())
            {
                i = utils::nextBound(toks, i, &Token::hasNode);
                i = utils::nextSegment(toks, start, i);
                if (!handleValueChange(std::span<Token*>(toks.data() + start, i - start))) return false;
            }
            else if (tok.isAction())
            {
                if (!commitStaged(staged)) return false;

                const tree::CommandNode& actionNode = tok.node.node();
                std::span<Token*> actionRest(toks.data() + start, toks.size() - start);

                const bool acted = execution::runAction(ctx, actionNode, actionRest);
                return acted;
            }
            else
            {
                // A bare keyword: it routed the parse here but writes nothing.
                ++i;
            }
        }

        return commitStaged(staged);
    }

bool Executor::commitStaged(std::vector<Token*>& staged)
{
        if (staged.empty()) return true;

        const bool ok = execution::commitTuples(ctx, staged);
        staged.clear();
        return ok;
    }

void Executor::orderByScope(std::vector<Token*>& toks)
{
        std::vector<Block> block(toks.size());

        Block current;
        uint32_t next = 1;

        for (size_t i = 0; i < toks.size(); i++)
        {
            Token* t = toks[i];
            if (!t) continue;

            if (t->modeFlagged()) current = Block{ true, 0 };
            else if (t->isTraverse() || t->deferredWrite) current = Block{ false, next++ };

            block[i] = current;

            if (t->modeExit()) break;
        }

        std::vector<size_t> order(toks.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;

        std::stable_sort(order.begin(), order.end(),
            [&](size_t a, size_t b) { return block[a] < block[b]; });

        std::vector<Token*> sorted;
        sorted.reserve(toks.size());
        for (size_t i : order) sorted.push_back(toks[i]);

        toks.swap(sorted);
    }

bool Executor::handleModeChange(std::span<Token*> toks, Scope retTo)
{
        const Token* binding = nullptr;
        for (Token* t : toks)
            if (t && t->modeFlagged()) binding = t;

        if (!binding) return false;

        const tree::CommandNode& bound = binding->node.node();

        // No field bound: keep the caller's own scope rather than resolving a new one.
        if (bound.hasModeChangeCarriesScope())
            return nav.changeMode(utils::modeOf(bound), retTo.ptr, retTo.registry,
                                   retTo.ptr, retTo.registry);

        bool ok = false;
        utils::visitBound(ctx, bound, [&](auto&& field)
        {
            using Visited = std::remove_cvref_t<decltype(field)>;

            if constexpr (config::IsRefContainer<Visited>)
            {
                auto& entered = field.get();
                ok = nav.changeMode(
                    utils::modeOf(bound), static_cast<void*>(&entered),
                    TreeNavigator::registryIdOf<std::remove_reference_t<decltype(entered)>>(),
                    retTo.ptr, retTo.registry);
            }
            else if constexpr (config::IsOptionalRefContainer<Visited>)
            {
                if (ctx.negate || ctx.defaulted)
                {
                    field.reset();
                    ok = true;
                    return;
                }

                auto& entered = field.get();
                ok = nav.changeMode(
                    utils::modeOf(bound), static_cast<void*>(&entered),
                    TreeNavigator::registryIdOf<std::remove_reference_t<decltype(entered)>>(),
                    retTo.ptr, retTo.registry);
            }
            else if constexpr (requires { typename Visited::Field; })
            {
                using Field = typename Visited::Field;

                if constexpr (config::IsOwnedListField<Field>)
                {
                    using Key = typename Field::key;

                    Key key{};
                    if (!utils::resolveKey<Key>(toks, key) && !std::ranges::range<Key>) return;

                    if (ctx.negate || ctx.defaulted)
                    {
                        field.erase(key);
                        ok = true;
                        return;
                    }

                    auto& entered = *field.emplaceBack(key, binding->nodeIdx);
                    ok = nav.changeMode(
                        utils::modeOf(bound), static_cast<void*>(&entered),
                        TreeNavigator::registryIdOf<std::remove_reference_t<decltype(entered)>>(),
                        retTo.ptr, retTo.registry);
                }
            }
        });
        return ok;
    }

bool Executor::handleModeExit(Token* t)
{
        if (t && t->node.name() != "end")
        {
            return nav.popMode();
        }

        while (isConfigurationMode(nav.getMode()) && nav.popMode()) {}

        return true;
    }

bool Executor::handleTraverse(std::span<Token*> toks)
{
        // deferredWrite also lands here: a deferred traverse merged with a resolver that bound no field of its own.
        const Token* binding = nullptr;
        for (Token* t : toks)
            if (t && (t->isTraverse() || t->deferredWrite)) binding = t;

        if (!binding) return false;

        const tree::CommandNode& bound = binding->node.node();

        bool ok = false;
        utils::visitBound(ctx, bound, [&](auto&& field)
        {
            using Visited = std::remove_cvref_t<decltype(field)>;

            if constexpr (config::IsRefContainer<Visited>)
            {
                auto& moved = field.get();
                ctx.rescope(static_cast<void*>(&moved),
                             TreeNavigator::registryIdOf<std::remove_reference_t<decltype(moved)>>());
                ok = true;
            }
            else if constexpr (config::IsOptionalRefContainer<Visited>)
            {
                if (ctx.negate || ctx.defaulted)
                {
                    field.reset();
                    ok = true;
                    return;
                }

                auto& moved = field.get();
                ctx.rescope(static_cast<void*>(&moved),
                             TreeNavigator::registryIdOf<std::remove_reference_t<decltype(moved)>>());
                ok = true;
            }
            else if constexpr (requires { typename Visited::Field; })
            {
                using Field = typename Visited::Field;

                if constexpr (config::IsOwnedListField<Field>)
                {
                    using Key = typename Field::key;

                    Key key{};
                    bool resolved = utils::resolveKey<Key>(toks, key);
                    if (!resolved)
                    {
                        bool spelled = false;
                        for (const Token* t : toks)
                            if (t && t->pattern != P_NONE) { spelled = true; break; }
                        if (spelled || !std::is_default_constructible_v<Key>) return;
                        ctx.pendingCtxField = static_cast<uint8_t>(bound.enumIndex());
                        ok = true;
                        return;
                    }

                    ctx.pendingCtxField = Context::NO_FIELD;

                    if (ctx.negate || ctx.defaulted)
                    {
                        field.erase(key);
                        ok = true;
                        return;
                    }

                    auto* moved = field.emplaceBack(key, binding->nodeIdx);
                    if (!moved) return;

                    ctx.rescope(static_cast<void*>(moved),
                                 TreeNavigator::registryIdOf<std::remove_reference_t<decltype(*moved)>>());
                    ok = true;
                }
            }
        });

        return ok;
    }

bool Executor::handleShow(std::span<Token*> toks)
{
        if (toks.empty() || !toks[0]) return false;

        const tree::CommandNode& bound = toks[0]->node.node();

        std::vector<uint32_t> words;
        words.reserve(toks.size());
        for (Token* t : toks)
            if (t) words.push_back(::utils::tokenHash(t->value));

        return execution::handleShow(ctx, bound, words);
    }

bool Executor::handleBitMapFlags(std::span<Token*> toks)
{
        const tree::CommandNode& bound = toks.front()->node.node();

        bool ok = false;
        utils::visitBound(ctx, bound, [&](auto&& accessor)
        {
            using Visited = std::remove_cvref_t<decltype(accessor)>;

            if constexpr (requires { typename Visited::Field; })
            {
                if constexpr (utils::TokenWritable<typename Visited::Field>)
                    ok = execution::applyBitMapFlags(accessor, ctx, toks);
            }
        });

        return ok;
    }

bool Executor::handleValueChange(std::span<Token*> toks)
{
        Token& value = *toks[0];
        Token* extra = toks.size() > 1 ? toks[1] : nullptr;

        const tree::CommandNode& bound = value.node.node();

        bool ok = !ctx.negate && !ctx.defaulted;
        utils::visitBound(ctx, bound, [&](auto&& accessor)
        {
            using Visited = std::remove_cvref_t<decltype(accessor)>;

            if constexpr (requires { typename Visited::Field; })
            {
                using Field = typename Visited::Field;
                if constexpr (utils::TokenWritable<Field>)
                {
                    using Value = typename Field::type;

                    if constexpr (std::is_enum_v<Value>)
                    {
                        if (value.enumChange())
                        {
                            if (!utils::handleValueReset(accessor, ctx))
                                accessor.set(static_cast<Value>(value.enumIdx),
                                             value.nodeIdx);
                            ok = true;
                        }
                        else
                        {
                            ok = utils::setFieldValue(accessor, ctx, &value);
                        }
                    }
                    else if constexpr (std::is_same_v<bool, Value>)
                    {
                        utils::setToggleValue(accessor, ctx, value.nodeIdx);
                        ok = true;
                    }
                    else if constexpr (utils::DoubleValued<Value>)
                    {
                        ok = utils::setDoubleFieldValue(accessor, ctx, &value, extra);
                    }
                    else
                    {
                        ok = utils::setFieldValue(accessor, ctx, &value);
                    }
                }
                else if constexpr (utils::ScalarListWritable<Field>)
                {
                    using Node = typename Field::element;

                    Node entry{};
                    bool built = false;

                    if constexpr (utils::DoubleValued<Node>)
                        built = utils::setDoubleTupleElement(entry, &value, extra);
                    else
                        built = utils::setTupleElement(entry, &value);

                    if (built)
                        ok = utils::setListEntry(accessor, ctx, entry, utils::deeperNode(&value, extra));
                }
                else if constexpr (config::IsValueField<Field> && utils::IsTuple<typename Field::type>::value)
                {
                    using Node = typename Field::type;
                    Node staging = accessor.hasValue() ? accessor.load() : Node{};
                    ok = utils::setValueEntry(accessor, ctx, staging, value.nodeIdx);
                }
            }
        });

        return ok;
    }
}
