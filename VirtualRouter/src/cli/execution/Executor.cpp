/**
 * @file Executor.cpp
 * @brief Out-of-line definition of the executor's command handlers.
 */

#include "cli/execution/Executor.hpp"
#include "cli/session/CliSession.h"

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
    unnamedEntries.clear();
    unnamedListEmpty = false;
    pinnedEntry = {nullptr, 0};

    const bool ok = executeOnce(tokens);
    if (ok || !lookupOnly || (unnamedEntries.empty() && !unnamedListEmpty)) return ok;

    if (unnamedEntries.empty())
    {
        // An API client gets the empty document, which already says there is nothing.
        if (!ctx.terminal.showJson) ctx.terminal.controller.print("% Nothing is configured to show\r\n");
        return true;
    }

    const auto entries = std::move(unnamedEntries);
    unnamedEntries.clear();
    bool any = false;
    for (const auto& entry : entries)
    {
        pinnedEntry = entry;
        unnamedEntries.clear();
        any |= executeOnce(tokens);
    }
    pinnedEntry = {nullptr, 0};
    unnamedEntries.clear();
    return any;
}

bool Executor::executeOnce(std::span<Token> tokens)
{
        std::vector<Token*> staged;

        ctx.pendingCtxField = Context::NO_FIELD;

        RegistryScope scope(ctx);
        repeats.clear();

        lastWord = nullptr;
        for (const Token& t : tokens)
            if (!t.node.valid() || t.node.name() != "<cr>") lastWord = &t;

        std::vector<Token*> toks = utils::pairDeferredTokens(tokens);

        lookupOnly = std::any_of(toks.begin(), toks.end(), [](const Token* t) { return t && t->isShow(); });
        if (lookupOnly)
        {
            std::vector<Token*> inLineOrder;
            inLineOrder.reserve(tokens.size());
            for (Token& t : tokens)
            {
                if (std::find(toks.begin(), toks.end(), &t) != toks.end())
                    inLineOrder.push_back(&t);
                else if (t.deferred() && t.hasNode())
                {
                    t.deferredWrite = true;
                    inLineOrder.push_back(&t);
                }
            }
            toks = std::move(inLineOrder);
        }

        orderByScope(toks);

        size_t followed = 0;     // Words already shown to followRepeatSets.
        bool leftMode = false;   // A mode change or exit moved the session, so no set's scope applies after it.

        auto followTo = [&](size_t end)
        {
            for (; !leftMode && followed < end; ++followed)
                if (!followRepeatSets(*toks[followed], staged)) return false;
            return true;
        };

        for (size_t i = 0; i < toks.size(); )
        {
            const size_t start = i;
            Token& tok = *toks[i];

            if (!followTo(start + 1)) return false;

            if (tok.modeFlagged())
            {
                if (!commitStaged(staged)) return false;

                i = utils::nextBound(toks, i, &Token::modeFlagged);
                leftMode = true;

                if (!handleModeChange(std::span<Token*>(toks.data() + start, i - start),
                                      scope.release())) return false;
            }
            else if (tok.isTraverse())
            {
                if (!commitStaged(staged)) return false;

                i = utils::nextBound(toks, i, &Token::isTraverse);
                scope.arm();
                if (!handleTraverse(std::span<Token*>(toks.data() + start, i - start))) return false;

                // A traversal that carries its show (`show ip ospf neighbor`): the show runs in the scope it just entered.
                if (tok.isShow())
                {
                    const size_t showEnd = utils::nextBound(toks, start, &Token::isShow);
                    i = std::max(i, showEnd);

                    const bool deeperShow = std::any_of(toks.begin() + static_cast<std::ptrdiff_t>(i), toks.end(),
                                                        [](const Token* t) { return t && t->isShow(); });
                    if (!deeperShow && !handleShow(std::span<Token*>(toks.data() + start, showEnd - start), toks)) return false;
                }
            }
            else if (tok.isShow())
            {
                if (!commitStaged(staged)) return false;

                i = utils::nextBound(toks, i, &Token::isShow);

                const bool deeperShow = std::any_of(toks.begin() + static_cast<std::ptrdiff_t>(i), toks.end(),
                                                    [](const Token* t) { return t && t->isShow(); });
                if (deeperShow) continue;

                if (!handleShow(std::span<Token*>(toks.data() + start, i - start), toks)) return false;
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
                leftMode = true;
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
                // A value's run also ends where the write scope moves, which a repeat set can do after a value.
                i = utils::nextBound(toks, i, &Token::isTraverse);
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

        // The last run may have taken in later words, and a `no` line resets from the scope of the very last.
        if (!followTo(toks.size()) || !commitStaged(staged)) return false;

        if ((ctx.negate || ctx.defaulted) && !lookupOnly && lastWord) resetBelow(*lastWord);

        return true;
    }

bool Executor::followRepeatSets(const Token& word, std::vector<Token*>& staged)
{
        if (!word.node.valid()) return true;

        for (size_t i = repeats.size(); i-- > 0; )
        {
            bool member = false;
            for (size_t c = 0; !member && c < repeats[i].set.size(); ++c)
                member = repeats[i].set.at(c).nodeIndex() == word.node.nodeIndex();
            if (!member) continue;

            // A member of an outer set closes the sets opened inside it.
            repeats.erase(repeats.begin() + static_cast<std::ptrdiff_t>(i) + 1, repeats.end());
            RepeatSet& open = repeats.back();

            if (!open.entered)
            {
                open.entered = true;
                open.scope = {ctx.ctx, ctx.ctxRegistry};
                open.pendingField = ctx.pendingCtxField;
            }
            else if (open.scope.ptr != ctx.ctx || open.pendingField != ctx.pendingCtxField)
            {
                if (!commitStaged(staged)) return false;
                ctx.rescope(open.scope.ptr, open.scope.registry);
                ctx.pendingCtxField = open.pendingField;
            }
            break;
        }

        if (word.node.hasProp(tree::CommandNode::RECURSIVE))
            repeats.push_back({.set = word.node});

        return true;
    }

void Executor::resetBelow(const Token& word)
{
        // A pending list entry is skipped too: looking a field up would create it.
        if (!word.node.valid() || ctx.pendingCtxField != Context::NO_FIELD) return;

        const tree::CommandNode& keyword = word.node.node();
        if (!keyword.has(tree::CommandNode::NEGATE_ALL) || keyword.hasConfig() || keyword.hasAction()
            || keyword.has(tree::CommandNode::MODE_CHANGE))
            return;

        for (size_t i = 0; i < word.node.size(); ++i)
        {
            const tree::Command child = word.node.at(i);
            const tree::CommandNode& bound = child.node();
            if (!bound.hasConfig() || bound.hasTuple() || bound.has(tree::CommandNode::MODE_CHANGE)) continue;

            utils::visitBound(ctx, bound, [&](auto&& accessor)
            {
                using Visited = std::remove_cvref_t<decltype(accessor)>;

                if constexpr (requires { typename Visited::Field; })
                {
                    if constexpr (utils::TokenWritable<typename Visited::Field>)
                        utils::handleValueReset(accessor, ctx);
                }
            });
        }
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
                    ctx.rescope(retTo.ptr, retTo.registry);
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
                        ctx.rescope(retTo.ptr, retTo.registry);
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
        size_t bindingAt = 0;
        for (size_t t = 0; t < toks.size(); ++t)
            if (toks[t] && (toks[t]->isTraverse() || toks[t]->deferredWrite))
            {
                binding = toks[t];
                bindingAt = t;
            }

        if (!binding) return false;

        const tree::CommandNode& bound = binding->node.node();

        // The key ends at the traversal's own word: words after it are other commands' values.
        const std::span<Token*> keyToks = toks.first(bindingAt + 1);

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
                    bool resolved = utils::resolveKey<Key>(keyToks, key);

                    if (lookupOnly)
                    {
                        using ChildReg = typename Field::type;
                        const uint16_t childId = TreeNavigator::registryIdOf<ChildReg>();
                        auto& entries = field.get();

                        void* target = nullptr;
                        if (resolved)
                        {
                            auto found = entries.find(key);
                            if (found == entries.end()) return;
                            target = static_cast<void*>(found->second);
                        }
                        else if (pinnedEntry.first && pinnedEntry.second == childId)
                        {
                            target = pinnedEntry.first;
                        }
                        else if (const auto fallback = (binding->traverseAll || bound.hasTraverseAll()) ? entries.end()
                                                                                                       : entries.find(Key{});
                                 fallback != entries.end())
                        {
                            target = static_cast<void*>(fallback->second);
                        }
                        else
                        {
                            unnamedListEmpty = entries.empty();
                            for (const auto& [name, entry] : entries)
                                unnamedEntries.emplace_back(static_cast<void*>(entry), childId);
                            return;
                        }

                        ctx.pendingCtxField = Context::NO_FIELD;
                        ctx.rescope(target, childId);
                        ok = true;
                        return;
                    }

                    if (!resolved)
                    {
                        bool spelled = false;
                        for (const Token* t : keyToks)
                            if (t && t->pattern != P_NONE) { spelled = true; break; }
                        if (spelled || !std::is_default_constructible_v<Key>) return;
                        ctx.pendingCtxField = static_cast<uint8_t>(bound.enumIndex());
                        ok = true;
                        return;
                    }

                    ctx.pendingCtxField = Context::NO_FIELD;

                    if (ctx.negate || ctx.defaulted)
                    {
                        // `no` removes the entry only when the line ends on its key; with more words it is the path to them.
                        if (binding == lastWord)
                        {
                            field.erase(key);
                            ok = true;
                            return;
                        }

                        auto& entries = field.get();
                        auto found = entries.find(key);
                        if (found == entries.end()) return;

                        using ChildReg = typename Field::type;
                        ctx.rescope(static_cast<void*>(found->second), TreeNavigator::registryIdOf<ChildReg>());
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

bool Executor::handleShow(std::span<Token*> run, std::span<Token*> line)
{
        if (run.empty() || !run[0]) return false;

        const tree::CommandNode& bound = run[0]->node.node();

        std::vector<uint32_t> words;
        std::vector<std::string> typedValues;
        const Token* previousWord = nullptr; // The keyword just before, which a number may complete into an interface name.
        for (auto it = std::find(line.begin(), line.end(), run[0]); it != line.end(); ++it)
        {
            const Token* t = *it;
            if (!t || !t->node.valid()) continue;

            if (t->pattern != P_NONE)
            {
                // An interface is two tokens, its type word and its number; a show takes the pair as one value.
                if (previousWord && !words.empty() && interface::InterfaceKey(previousWord->value, t->value).getId() != 0)
                {
                    words.pop_back();
                    typedValues.emplace_back(std::string(previousWord->value) + ' ' + std::string(t->value));
                }
                else
                {
                    typedValues.emplace_back(t->value);
                }
                previousWord = nullptr;
            }
            else
            {
                words.push_back(::utils::tokenHash(t->value));
                previousWord = t;
            }
        }

        std::string text;
        for (const Token* t : line)
            if (t && t->node.valid())
            {
                if (!text.empty()) text += ' ';
                text += t->value;
            }

        return execution::handleShow(ctx, bound, words, typedValues, text);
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
                            ok = utils::setFieldValue(accessor, ctx, toks);
                        }
                    }
                    else if constexpr (std::is_same_v<bool, Value>)
                    {
                        utils::setToggleValue(accessor, ctx, value.nodeIdx);
                        ok = true;
                    }
                    else
                    {
                        ok = utils::setFieldValue(accessor, ctx, toks);
                    }
                }
                else if constexpr (utils::ScalarListWritable<Field>)
                {
                    using Node = typename Field::element;

                    Node entry{};
                    const size_t used = utils::takeValue(entry, toks);

                    if (used)
                        ok = utils::setListEntry(accessor, ctx, entry, utils::valueNode(toks, used));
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
