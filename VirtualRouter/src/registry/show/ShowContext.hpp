/**
 * @file ShowContext.hpp
 * @brief The values a show hands its format, looked up by the names its ${...} expressions use.
 * @ingroup SHOW
 */

#ifndef SHOW_CONTEXT_HPP
#define SHOW_CONTEXT_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "utils/TokenHash.hpp"

namespace show
{
/**
 * @brief A prop's value as a format sees it.
 *
 * Either a piece of text, or, when @c isList is set, a list whose @c items are themselves Values (nested lists
 * come from props under more than one list parent). @c text is unused for a list.
 */
struct Value
{
    std::string text;
    std::vector<Value> items;
    bool isList = false;
};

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
     * @brief A context that reads props from @p root through the prop tree @p TREE.
     *
     * @tparam TREE Prop tree type (the `Tree` struct DEFINE_PROP_TREE declares) whose Root is the type of @p root.
     * @param root  The object the tree's fetchers read; it must outlive the context.
     * @return A context bound to @p root.
     */
    template <typename TREE>
    static ShowContext of(typename TREE::Root& root);

    /**
     * @brief A context that owns its root, for a tree whose Root is built fresh per show rather than one that
     * reads an object that already lives elsewhere (see of()).
     *
     * of() only stores a raw pointer to @p root, so whoever builds a fresh Root (nothing else references it,
     * unlike Global) must keep it alive for as long as the ShowContext does; this is that lifetime holder.
     * The context takes @p root over as its sole owner and deletes it in its own destructor, so a ShowContext
     * built this way can be moved but not copied.
     *
     * @tparam TREE Prop tree type whose Root is the type of @p root.
     * @param root  The root, heap-allocated with new; its ownership is taken by the context, which deletes
     *              it in its own destructor.
     * @return A context that owns @p root.
     */
    template <typename TREE>
    static ShowContext owning(typename TREE::Root* root);

    ShowContext(ShowContext&& other) noexcept { *this = std::move(other); }

    /// @brief Takes over @p other's owned root (if any) rather than copying it, so only one side ever deletes it.
    ShowContext& operator=(ShowContext&& other) noexcept
    {
        if (this == &other) return *this;
        reset();
        root = other.root; owned = other.owned; destroy = other.destroy;
        fn = other.fn; scope = other.scope; fallback = other.fallback;
        frames = std::move(other.frames); cache = std::move(other.cache);
        other.owned = nullptr;
        return *this;
    }
    ShowContext(const ShowContext&) = delete;
    ShowContext& operator=(const ShowContext&) = delete;

    /// @brief Deletes the owned root, if this context has one.
    ~ShowContext() { reset(); }

    /**
     * @brief Reads a prop in place, without copying it.
     *
     * Each prop is fetched on first use and cached, so a render that reads the same prop for every row calls its
     * fetcher once. A prop under a list parent holds one item per parent item; each list being iterated narrows the
     * result to the current item.
     *
     * @param tok Token hash of the prop's name, or of `ITEM` for the item of the innermost list being iterated.
     * @return The value, or null when neither this context nor its fallback knows the name (or no list is open for ITEM).
     *         The pointer is valid until the next enter() or leave().
     */
    const Value* peek(uint32_t tok) const
    {
        if (tok == "ITEM"_tok) return frames.empty() ? nullptr : &frames.back().item;

        auto it = cache.find(tok);
        if (it == cache.end()) it = cache.emplace(tok, resolve(tok)).first;
        if (!it->second) return nullptr;

        const Fetched& fetched = *it->second;
        const Value* at = &fetched.value;
        for (uint32_t list : fetched.chain)
        {
            const Frame* f = frame(list);
            if (!f || !at->isList || f->index >= at->items.size()) break;
            at = &at->items[f->index];
        }
        return at;
    }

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
     * @brief Makes @p other answer for names this context does not have.
     *
     * Lets a format render with real values where they exist and stand-ins elsewhere (see PlaceholderScope).
     *
     * @param other The context to fall back to; it must outlive every lookup on this one.
     */
    void fallBackTo(const ShowContext& other) { fallback = &other; }

    /**
     * @brief Starts iterating a list: props nested under it narrow to @p index, and `ITEM` reads @p item.
     *
     * Every enter() must be paired with a leave(). Frames nest, and the innermost one wins for `ITEM`.
     *
     * @param list  Token hash of the list prop's name.
     * @param index Position of the current item in the list.
     * @param item  Value of the current item, returned for `ITEM` until leave().
     */
    void enter(uint32_t list, size_t index, Value item) { frames.push_back({list, index, std::move(item)}); }
    void leave() { frames.pop_back(); }

private:
    using LookupFn = bool(*)(uint32_t tok, void* root, Value& out);
    using ScopeFn = void(*)(uint32_t tok, void* root, std::vector<uint32_t>& out);

    /// @brief One list being iterated: which list, the current position in it and the item there.
    struct Frame
    {
        uint32_t list;
        size_t index;
        Value item;
    };

    /// @brief A prop fetched once and cached for the rest of the render.
    struct Fetched
    {
        Value value;                 ///< The prop's whole value, every item of every list parent.
        std::vector<uint32_t> chain; ///< The list parents it is nested under, outermost first.
    };

    using DeleteFn = void(*)(void*);

    ShowContext(void* r, LookupFn f, ScopeFn s) : root(r), fn(f), scope(s) {}

    void reset()
    {
        if (owned) destroy(owned);
        owned = nullptr;
    }

    // A name this context does not know may come from the fallback.
    std::optional<Fetched> resolve(uint32_t tok) const
    {
        Fetched fetched;
        const ShowContext* from = this;
        if (!fn(tok, root, fetched.value))
        {
            if (!fallback || !fallback->fn(tok, fallback->root, fetched.value)) return std::nullopt;
            from = fallback;
        }
        from->scope(tok, from->root, fetched.chain);
        return fetched;
    }

    const Frame* frame(uint32_t list) const
    {
        for (auto it = frames.rbegin(); it != frames.rend(); ++it)
            if (it->list == list) return &*it;
        return nullptr;
    }

    void* root;                            ///< The Root object fn/scope read; owned or borrowed depending on owned.
    void* owned = nullptr;                 ///< Non-null only when this context owns root; deleted via destroy.
    DeleteFn destroy = nullptr;             ///< Deletes owned as its real type; set only when owned is set.
    LookupFn fn;
    ScopeFn scope;
    const ShowContext* fallback = nullptr;
    std::vector<Frame> frames;
    mutable std::unordered_map<uint32_t, std::optional<Fetched>> cache;
};

inline void toValue(std::string v, Value& out) { out.text = std::move(v); }

inline void toValue(Value v, Value& out) { out = std::move(v); }

template <typename T>
void toValue(std::vector<T> v, Value& out)
{
    out.isList = true;
    out.items.resize(v.size());
    for (size_t i = 0; i < v.size(); ++i) toValue(std::move(v[i]), out.items[i]);
}

template <typename TREE>
ShowContext ShowContext::owning(typename TREE::Root* root)
{
    ShowContext context = of<TREE>(*root);
    context.owned = root;
    context.destroy = [](void* p) { delete static_cast<typename TREE::Root*>(p); };
    return context;
}

template <typename TREE>
ShowContext ShowContext::of(typename TREE::Root& root)
{
    return ShowContext(&root,
        [](uint32_t tok, void* r, Value& out) {
            return TREE::visitProp(tok, *static_cast<typename TREE::Root*>(r),
                                   [&](auto&& v) { toValue(std::move(v), out); });
        },
        [](uint32_t tok, void* r, std::vector<uint32_t>& out) {
            if constexpr (requires(typename TREE::Root& root) { TREE::scopeOf(tok, root, out); })
                TREE::scopeOf(tok, *static_cast<typename TREE::Root*>(r), out);
            else
                TREE::scopeOf(tok, out);
        });
}
}

#endif // SHOW_CONTEXT_HPP
