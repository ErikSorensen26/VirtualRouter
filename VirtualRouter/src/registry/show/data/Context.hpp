/**
 * @file Context.hpp
 * @brief The values a show hands its format, looked up by the names its ${...} expressions use.
 * @ingroup SHOW
 */

#ifndef SHOW_CONTEXT_HPP
#define SHOW_CONTEXT_HPP

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include "utils/TokenHash.hpp"
#include "registry/show/data/Stat.hpp"
#include "registry/show/data/Sources.hpp"
#include "registry/show/data/Value.hpp"

namespace show
{
/// @brief The names a context answers itself. Named constants, so a build that does not fold calls (debug) hashes them once, not on every read.
inline constexpr uint32_t ITEM_TOK = "ITEM"_tok;
inline constexpr uint32_t FIRST_TOK = "FIRST"_tok;
inline constexpr uint32_t LAST_TOK = "LAST"_tok;
inline constexpr uint32_t INDEX_TOK = "INDEX"_tok;

/**
 * @brief The values one show hands its format, looked up by the names its ${...} expressions use.
 * @ingroup SHOW
 *
 * Wraps a prop tree's root behind function pointers so the interpreter needs no template parameter. Each prop is
 * fetched once and cached, because a render reads the same prop for every row and the data does not change under it.
 * Items of a list parent must be stable across fetches, since a prop nested under a list is matched to its parent by index.
 */
class ShowContext
{
public:
    /**
     * @brief A context that reads props from @p root through the hand-written visitor @p TREE.
     *
     * Every protocol show goes through ofStat() now; this is for a caller that spells its props out by hand
     * instead (a test, or the placeholder scope a debug formatter renders against).
     *
     * @tparam TREE A type with `Root`, `visitProp(tok, root, sink)` and `scopeOf`, whose Root is the type of @p root.
     * @param root  The object the tree's fetchers read; it must outlive the context.
     * @return A context bound to @p root.
     */
    template <typename TREE>
    static ShowContext of(typename TREE::Root& root);

    /**
     * @brief A context that reads the props of a protocol's stat, which is the only thing a show may see of it.
     *
     * @tparam S A stat: a @ref show::StatBase or @ref show::StatRoot subclass.
     * @param stat The stat to read; it must outlive the context.
     * @return A context bound to @p stat.
     */
    template <show::IsStat S>
    static ShowContext ofStat(S& stat);

    ShowContext(ShowContext&&) noexcept = default;
    ShowContext& operator=(ShowContext&&) noexcept = default;
    ShowContext(const ShowContext&) = delete;
    ShowContext& operator=(const ShowContext&) = delete;

    /**
     * @brief A place a reader keeps the answer of one name, so reading it again skips the lookup.
     *
     * A parsed expression holds one per name it reads. The stamp says which cache the pointer came from; it changes
     * whenever the cache is replaced, and no two contexts share one, so a stale handle is simply looked up again.
     */
    struct Handle
    {
        uint64_t stamp = 0;
        const void* fetched = nullptr;
    };

    /**
     * @brief Reads a prop in place, without copying it.
     *
     * Each prop is fetched on first use and cached, so a render that reads the same prop for every row calls its
     * fetcher once. A prop under a list parent holds one item per parent item; each list being iterated narrows the
     * result to the current item.
     *
     * @param tok Token hash of the prop's name, or of `ITEM` for the item of the innermost list being iterated.
     * @return The value, or null when this context does not know the name (or no list is open for ITEM).
     *         The pointer is valid until the next enter() or leave().
     */
    const Value* peek(uint32_t tok) const
    {
        Handle handle;
        return peek(tok, handle);
    }

    /// @brief peek() that remembers where the prop lives in @p handle, for a reader that reads the same name for every row.
    const Value* peek(uint32_t tok, Handle& handle) const
    {
        if (tok == ITEM_TOK) return frames.empty() ? nullptr : frames.back().item;

        const Fetched* fetched = fetchWith(tok, handle);
        if (!fetched)
        {
            noteUnknown(tok);
            return nullptr;
        }
        return walk(*fetched);
    }

    /// @brief Where a prop a loop reads lives: a scalar, a list of Values, or a flat column.
    struct ColumnRef
    {
        const Value* value = nullptr;       ///< The scalar, or the list holding one Value per item.
        ColumnView column;                  ///< Set instead of @c value when the prop is held flat.
        bool flat = false;
        bool perItem = false;               ///< True when there is one entry per item of the loop's list.
        const RowSource* row = nullptr;     ///< Set instead of both when each item's text is read from its child as it is needed.
        PropReaders readers;                ///< Reads this prop of one child, when @c row is set.
        uint32_t slot = 0;                  ///< Which of the loop's per-row memos holds this name's text for the current row.
        uint32_t tok = 0;                   ///< The name, so every read of it in a loop shares one memo.

        /// @brief True when the name is bound at all.
        bool bound() const noexcept { return value || flat || row; }
    };

    /**
     * @brief Finds where a prop read inside a loop over list @p list lives, so a loop can read it by position without a lookup per row.
     *
     * Only a prop that is the same for every item (a scalar) or one held as one entry per item of exactly that list
     * can be bound; anything else (a name nested under another list, `ITEM`, an unknown name) is left to peek().
     *
     * @param tok    Token hash of the prop's name.
     * @param handle The reader's handle for the name, as peek() takes.
     * @param list   Token hash of the list the loop iterates.
     * @param items  Item count of that list, which a per-item prop must match.
     * @param[out] out Where it lives.
     * @param byRow  Try binding to the children's own members first, which needs no column made.
     * @return False when the name cannot be bound.
     */
    bool bindColumn(uint32_t tok, Handle& handle, uint32_t list, size_t items, ColumnRef& out, bool byRow = true) const
    {
        if (tok == ITEM_TOK) return false;

        if (byRow && bindByRow(tok, list, items, out)) return true;

        const Fetched* fetched = fetchWith(tok, handle);
        if (!fetched) return false;
        out = ColumnRef{};
        if (fetched->chain.empty())
        {
            out.value = &fetched->materialized();
            return true;
        }
        if (fetched->chain.size() != 1 || fetched->chain[0] != list) return false;
        if (fetched->flat)
        {
            out.column = fetched->owned.view();
            if (out.column.size() != items) return false;
            out.flat = true;
        }
        else
        {
            if (!fetched->value.isList || fetched->value.items.size() != items) return false;
            out.value = &fetched->value;
        }
        out.perItem = true;
        return true;
    }

    /// @brief A list prop read whole: its Values, or the flat column when it is held that way, with its length.
    struct ListRef
    {
        const Value* value = nullptr;
        ColumnView column;
        bool flat = false;
        size_t count = 0;
    };

    /**
     * @brief Reads a list prop for a loop that does not need its items as Values, without making them.
     *
     * @param tok Name hash of the prop.
     * @param handle Handle of the item being read from.
     * @param out Receives the list reference.
     * @return False when the name is unknown, is not a list, or is nested under another list.
     */
    bool listRef(uint32_t tok, Handle& handle, ListRef& out) const
    {
        if (tok == ITEM_TOK) return false;
        const Fetched* fetched = fetchWith(tok, handle);
        if (!fetched || !fetched->chain.empty()) return false;
        if (fetched->flat)
        {
            out.column = fetched->owned.view();
            out.flat = true;
            out.count = out.column.size();
            return true;
        }
        if (!fetched->value.isList) return false;
        out.value = &fetched->value;
        out.count = fetched->value.items.size();
        return true;
    }

    /// @brief The truth of a flat list read whole, which needs none of its texts made into Values; nullopt for any other name.
    std::optional<bool> peekFlatTruth(uint32_t tok, Handle& handle) const
    {
        if (tok == ITEM_TOK) return std::nullopt;
        const Fetched* fetched = fetchWith(tok, handle);
        if (!fetched || !fetched->flat || !fetched->chain.empty()) return std::nullopt;
        return fetched->owned.view().size() != 0;
    }

    /**
     * @brief Lets go of the lists the fetched props were read from.
     *
     * Everything a format reads has been taken out of them by then, and some hold an RCU guard for every entry they
     * point at, so a show lets them go as soon as it has collected what it needs and not when it is done. A prop
     * fetched afterwards builds its list again.
     */
    void releaseProviders() const
    {
        rowSources.clear();
        providers.clear();
    }

    /// @brief Makes the lists of children readable by row, so a table takes a prop from each child as it writes the row.
    void streamRows(bool on) noexcept { streaming = on; }

    /**
     * @brief Copies a prop's value out; use peek() when the copy is not needed.
     *
     * @param tok Token hash of the prop's name.
     * @param out Receives the value when the prop exists; untouched otherwise.
     * @return True when the prop exists.
     */
    bool lookup(uint32_t tok, Value& out) const
    {
        const Value* v = peek(tok);
        if (!v) return false;
        out = *v;
        return true;
    }

    /**
     * @brief Like lookup(), for a prop the format called with `@N`: `${networks(@1)}`.
     *
     * @param tok   Token hash of the prop's name.
     * @param index The N of `@N`, from 1.
     * @param out   Receives the value when the prop exists.
     * @return True when the prop exists.
     */
    bool lookupCall(uint32_t tok, int index, Value& out) const
    {
        callRead = true;
        // What was read before this call, the prop itself or rows under it, was read without the argument.
        const auto [it, inserted] = calls.try_emplace(tok, index);
        if (inserted || it->second != index)
        {
            it->second = index;
            retire();
        }
        return lookup(tok, out);
    }

    /// @brief The values typed on the line, which `@N` names by position; they must outlive the context.
    void setArguments(std::span<const std::string> values) { arguments = values; }

    /**
     * @brief Makes a render that reads a name nothing here declares count as not served.
     *
     * A stat serves a format when every prop the sections the typed words select read exists on it. A context told to
     * require known names remembers a read of any other name, and unserved() then says so. Left off, such a name reads
     * as empty, which is what a format printing the state of a missing feature relies on.
     */
    void requireKnownNames() { strict = true; }

    /// @brief True when requireKnownNames() was called.
    bool requiresKnownNames() const { return strict; }

    /// @brief True when known names are required and a render has read one this context does not declare.
    bool unserved() const { return strict && unknownRead; }

    /// @brief Names the cache the values handed out now live in; it changes when a call sets that cache aside.
    uint64_t cacheStamp() const noexcept { return stamp; }

    /// @brief True when a prop the format reads was called with an `@N`, so the typed values were put to use.
    bool argumentsUsed() const { return callRead; }

    /**
     * @brief Starts iterating a list: props nested under it narrow to @p index, and `ITEM` reads @p item.
     *
     * Every enter() must be paired with a leave(). Frames nest, and the innermost one wins for `ITEM`.
     *
     * @param list  Token hash of the list prop's name.
     * @param index Position of the current item in the list.
     * @param item  Value of the current item, returned for `ITEM` until leave().
     */
    void enter(uint32_t list, size_t index, Value item)
    {
        auto kept = std::make_unique<Value>(std::move(item));
        const Value* at = kept.get();
        frames.push_back({list, index, at, std::move(kept)});
    }

    /// @brief enter() for an item that lives in a list this context or the caller keeps alive until leave(); nothing is copied.
    void enter(uint32_t list, size_t index, const Value* item) { frames.push_back({list, index, item, nullptr}); }

    void leave() { frames.pop_back(); }

private:
    using LookupFn = bool(*)(uint32_t tok, void* root, const CallArgs& args, Value& out);
    using ScopeFn = void(*)(uint32_t tok, void* root, std::vector<uint32_t>& out);

    /// @brief One list being iterated: which list, the current position in it and the item there.
    struct Frame
    {
        uint32_t list;
        size_t index;
        const Value* item;              ///< The current item; owned by @c owned, or by whoever iterates the list.
        std::unique_ptr<Value> owned;   ///< Set only for an item enter() was handed by value.
    };

    /// @brief A prop fetched once and cached for the rest of the render.
    struct Fetched
    {
        mutable Value value;         ///< The prop's whole value, every item of every list parent; made on first use when held flat.
        std::vector<uint32_t> chain; ///< The list parents it is nested under, outermost first.
        Column owned;                ///< The prop as one text per item, when @c flat.
        bool flat = false;           ///< The prop is a list of plain texts and is read as a column.
        mutable bool valueReady = true;

        /// @brief The value, building it from the column the first time something asks for a flat prop as Values.
        const Value& materialized() const
        {
            if (!valueReady)
            {
                valueReady = true;
                const ColumnView view = owned.view();
                value.isList = true;
                value.items.assign(view.size(), Value{});
                for (size_t i = 0; i < view.size(); ++i) value.items[i].text.assign(view.text(i));
            }
            return value;
        }
    };

    ShowContext(void* r, LookupFn f, ScopeFn s) : root(r), fn(f), scope(s) {}

    std::optional<Fetched> resolve(uint32_t tok) const
    {
        Fetched fetched;

        // Fills of the prop's own value may go flat; the target is only good for the length of this fetch.
        OwnedColumnSink sink(fetched.owned);
        FlatTarget target{&fetched.value, &sink, false};
        FlatTarget* const outer = flatSlot();
        flatSlot() = &target;
        const bool found = fn(tok, root, CallArgs{&providers, arguments, &calls, streaming ? &rowSources : nullptr}, fetched.value);
        flatSlot() = outer;
        if (!found) return std::nullopt;

        if (target.used)
        {
            fetched.flat = true;
            fetched.valueReady = false;
        }
        scope(tok, root, fetched.chain);
        return fetched;
    }

    /// @brief A prop that is a plain member of the list's children is read from each child as its row is written, with no column made.
    bool bindByRow(uint32_t tok, uint32_t list, size_t items, ColumnRef& out) const
    {
        if (!streaming) return false;
        const auto source = rowSources.find(list);
        if (source == rowSources.end() || source->second.count != items || source->second.shadowed(tok)) return false;

        const PropReaders readers = source->second.readers(tok);
        if (!readers.read) return false;
        out = ColumnRef{};
        out.row = &source->second;
        out.readers = readers;
        out.tok = tok;
        out.perItem = true;
        return true;
    }

    /// @brief The fetched prop for @p tok, resolving and caching it on first use; null when nothing declares the name.
    const Fetched* fetch(uint32_t tok) const
    {
        auto it = cache.find(tok);
        if (it == cache.end()) it = cache.emplace(tok, resolve(tok)).first;
        return it->second ? &*it->second : nullptr;
    }

    /// @brief fetch() through a reader's handle.
    const Fetched* fetchWith(uint32_t tok, Handle& handle) const
    {
        if (handle.stamp == stamp) return static_cast<const Fetched*>(handle.fetched);
        const Fetched* fetched = fetch(tok);
        handle.stamp = stamp;
        handle.fetched = fetched;
        return fetched;
    }

    /// @brief What @p fetched is at the list items being iterated now: narrowed through each list parent that has an open frame.
    const Value* walk(const Fetched& fetched) const
    {
        const Value* at = &fetched.materialized();
        for (uint32_t list : fetched.chain)
        {
            const Frame* f = frame(list);
            if (!f || !at->isList || f->index >= at->items.size()) break;
            at = &at->items[f->index];
        }
        return at;
    }

    /// @brief Remembers a read of a name nothing declares, which strict mode reports through unserved().
    void noteUnknown(uint32_t tok) const
    {
        // FIRST, LAST and INDEX are the loop markers show.xsd documents for `repeat`; no stat declares them, so
        // reading one is not a read of a prop the stat lacks.
        if (tok != FIRST_TOK && tok != LAST_TOK && tok != INDEX_TOK) unknownRead = true;
    }

    /// @brief Sets the cache aside, for a call that changes what a name reads as; pointers into it stay valid until the context dies.
    void retire() const
    {
        retired.push_back(std::move(cache));
        cache.clear();
        stamp = nextStamp();
    }

    static uint64_t nextStamp()
    {
        static std::atomic<uint64_t> counter{1};
        return counter.fetch_add(1, std::memory_order_relaxed);
    }

    const Frame* frame(uint32_t list) const
    {
        for (auto it = frames.rbegin(); it != frames.rend(); ++it)
            if (it->list == list) return &*it;
        return nullptr;
    }

    void* root;                            ///< The Root object fn/scope read; borrowed.
    LookupFn fn;
    ScopeFn scope;
    std::span<const std::string> arguments;      ///< The values typed on the line.
    mutable std::unordered_map<uint32_t, int> calls; ///< Prop name -> the `@N` it was called with.
    bool strict = false;                   ///< Set by requireKnownNames().
    mutable bool unknownRead = false;      ///< A peek() found no declaration for its name.
    mutable bool callRead = false;         ///< A render called a prop with an `@N`, so the typed values were put to use.
    std::vector<Frame> frames;
    mutable std::unordered_map<uint32_t, std::optional<Fetched>> cache;
    mutable ProviderCache providers;       ///< The lists props build on request, kept until releaseProviders().
    mutable RowSources rowSources;         ///< The lists of children that can be read by row, until releaseProviders().
    bool streaming = false;                ///< Lists of children are registered in rowSources as they are fetched.
    mutable std::vector<std::unordered_map<uint32_t, std::optional<Fetched>>> retired; ///< Caches a call replaced, kept so pointers handed out stay valid.
    mutable uint64_t stamp = nextStamp();  ///< Names the current cache; Handles from another stamp are stale.
};
}

#include "registry/show/data/Binding.hpp" // Defines ofStat() and of().

#endif // SHOW_CONTEXT_HPP
