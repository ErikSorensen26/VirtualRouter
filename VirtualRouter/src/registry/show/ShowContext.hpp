// ShowContext.hpp: the values a show hands its format, looked up by the names its ${...} expressions use.

#ifndef SHOW_CONTEXT_HPP
#define SHOW_CONTEXT_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "utils/TokenHash.hpp"

namespace show
{
struct Value
{
    std::string text;
    std::vector<Value> items;
    bool isList = false;
};

class ShowContext
{
public:
    template <typename TREE>
    static ShowContext of(typename TREE::Root& root);

    // A prop under a list parent yields one item per parent item; each list parent being iterated narrows it to the current one.
    // Each prop is fetched once and kept: a render reads the same prop for every row, and the data does not change under it.
    // The value is read in place; the pointer holds until the next enter() or leave().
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

    bool lookup(uint32_t tok, Value& out) const
    {
        const Value* v = peek(tok);
        if (!v) return false;
        out = *v;
        return true;
    }

    // Names this context lacks are looked up in @p other instead; @p other must outlive every lookup.
    void fallBackTo(const ShowContext& other) { fallback = &other; }

    // Iterating the list @p list at @p index; ITEM is @p item until the matching leave().
    void enter(uint32_t list, size_t index, Value item) { frames.push_back({list, index, std::move(item)}); }
    void leave() { frames.pop_back(); }

private:
    using LookupFn = bool(*)(uint32_t tok, void* root, Value& out);
    using ScopeFn = void(*)(uint32_t tok, void* root, std::vector<uint32_t>& out);

    struct Frame
    {
        uint32_t list;
        size_t index;
        Value item;
    };

    struct Fetched
    {
        Value value;                 ///< The prop's whole value, every item of every list parent.
        std::vector<uint32_t> chain; ///< The list parents it is nested under, outermost first.
    };

    ShowContext(void* r, LookupFn f, ScopeFn s) : root(r), fn(f), scope(s) {}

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

    void* root;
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
ShowContext ShowContext::of(typename TREE::Root& root)
{
    return ShowContext(&root,
        [](uint32_t tok, void* r, Value& out) {
            return TREE::visitProp(tok, *static_cast<typename TREE::Root*>(r),
                                   [&](auto&& v) { toValue(std::move(v), out); });
        },
        [](uint32_t tok, void* r, std::vector<uint32_t>& out) {
            // A tree whose scopes depend on its data takes its root; a generated prop tree's are fixed.
            if constexpr (requires(typename TREE::Root& root) { TREE::scopeOf(tok, root, out); })
                TREE::scopeOf(tok, *static_cast<typename TREE::Root*>(r), out);
            else
                TREE::scopeOf(tok, out);
        });
}
}

#endif // SHOW_CONTEXT_HPP
