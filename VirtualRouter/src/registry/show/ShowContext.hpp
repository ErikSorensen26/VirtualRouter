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
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "utils/TokenHash.hpp"
#include "registry/show/ShowBuilder.hpp"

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
 * @brief The values typed on the line, and which of them each prop the format called was handed.
 * @ingroup SHOW
 *
 * `${networks(@1)}` calls the prop `networks` with the first typed value. The call is recorded under the prop's name so
 * that the rows of the list it returns, which the interpreter reads by that same name, are fetched from the same call.
 */
struct CallArgs
{
    std::span<const std::string> values;                   ///< The typed values; `@1` is values[0].
    const std::unordered_map<uint32_t, int>* calls = nullptr; ///< Prop name -> the `@N` it was called with.

    /// @brief The text prop @p prop was called with; nothing when it was called with none or that position was not typed.
    std::optional<std::string_view> of(uint32_t prop) const
    {
        if (!calls) return std::nullopt;
        const auto it = calls->find(prop);
        if (it == calls->end() || it->second < 1 || static_cast<size_t>(it->second) > values.size()) return std::nullopt;
        return std::string_view(values[static_cast<size_t>(it->second) - 1]);
    }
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

    /**
     * @brief A context that reads the props of a protocol's stat, which is the only thing a show may see of it.
     *
     * @tparam S A @ref show::StatRoot subclass.
     * @param stat The stat to read; it must outlive the context.
     * @return A context bound to @p stat.
     */
    template <show::IsStat S>
    static ShowContext ofStat(S& stat);

    ShowContext(ShowContext&& other) noexcept { *this = std::move(other); }

    /// @brief Takes over @p other's owned root (if any) rather than copying it, so only one side ever deletes it.
    ShowContext& operator=(ShowContext&& other) noexcept
    {
        if (this == &other) return *this;
        reset();
        root = other.root; owned = other.owned; destroy = other.destroy;
        fn = other.fn; scope = other.scope; fallback = other.fallback;
        arguments = other.arguments; calls = std::move(other.calls);
        strict = other.strict; unknownRead = other.unknownRead;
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
        if (!it->second)
        {
            // FIRST, LAST and INDEX are the loop markers show.xsd documents for `repeat`; no stat declares them, so
            // reading one is not a read of a prop the stat lacks.
            if (tok != "FIRST"_tok && tok != "LAST"_tok && tok != "INDEX"_tok) unknownRead = true;
            return nullptr;
        }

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
     * @brief Like lookup(), for a prop the format called with `@N`: `${networks(@1)}`.
     *
     * @param tok   Token hash of the prop's name.
     * @param index The N of `@N`, from 1.
     * @param out   Receives the value when the prop exists.
     * @return True when the prop exists.
     */
    bool lookupCall(uint32_t tok, int index, Value& out) const
    {
        // What was read before this call, the prop itself or rows under it, was read without the argument.
        const auto [it, inserted] = calls.try_emplace(tok, index);
        if (inserted || it->second != index)
        {
            it->second = index;
            cache.clear();
        }
        return lookup(tok, out);
    }

    /// @brief The values typed on the line, which `@N` names by position; they must outlive the context.
    void setArguments(std::span<const std::string> values) { arguments = values; }

    /**
     * @brief Makes @p other answer for names this context does not have.
     *
     * Lets a format render with real values where they exist and stand-ins elsewhere (see PlaceholderScope).
     *
     * @param other The context to fall back to; it must outlive every lookup on this one.
     */
    void fallBackTo(const ShowContext& other) { fallback = &other; }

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

    /// @brief True when known names are required and a render has read one this context and its fallback do not declare.
    bool unserved() const { return strict && unknownRead; }

    /// @brief True when a prop the format reads was called with an `@N`, so the typed values were put to use.
    bool argumentsUsed() const { return !calls.empty(); }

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
    using LookupFn = bool(*)(uint32_t tok, void* root, const CallArgs& args, Value& out);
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
        if (!fn(tok, root, CallArgs{arguments, &calls}, fetched.value))
        {
            if (!fallback || !fallback->fn(tok, fallback->root, CallArgs{fallback->arguments, &fallback->calls}, fetched.value))
                return std::nullopt;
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
    std::span<const std::string> arguments;      ///< The values typed on the line.
    mutable std::unordered_map<uint32_t, int> calls; ///< Prop name -> the `@N` it was called with.
    bool strict = false;                   ///< Set by requireKnownNames().
    mutable bool unknownRead = false;      ///< A peek() found no declaration for its name.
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

/**
 * @brief Turns a protocol's stat into the name -> Value lookups a format makes, with no list to keep in step.
 * @ingroup SHOW
 *
 * A stat answers leaves itself (`fetch`); the binding adds the one thing a leaf cannot say: a list prop and the props
 * of its items. Both only exist as stat members, so the same reflection that finds a prop finds its list, and a name
 * a format uses resolves exactly when a member declares it.
 */
namespace binding
{
/// @brief True when stat @p T declares a prop named by @p tok of its own, ignoring what its lists yield.
template <typename T, std::size_t... Is>
constexpr bool declaresOver(uint32_t tok, std::index_sequence<Is...>)
{
    return ((refl::propHash<T, Is> == tok) || ...);
}

template <typename T>
constexpr bool declares(uint32_t tok)
{
    return declaresOver<T>(tok, std::make_index_sequence<refl::propCount<T>()>{});
}

/// @brief The stat behind one entry of a list: a borrowed reference, a borrowed pointer, or a value an external prop returned.
template <typename Kid>
decltype(auto) statOf(Kid& kid)
{
    if constexpr (IsStatRef<std::remove_cvref_t<Kid>>) return kid.get();
    else if constexpr (requires { *kid; }) return *kid;
    else return (kid);
}

/// @brief The children a list member holds, in a form the binder can iterate: a vector or view as is, a StatList as a fresh guarded view.
template <typename C>
std::vector<C>& kidsOf(std::vector<C>& kids) { return kids; }

template <typename C>
const std::vector<C>& kidsOf(const std::vector<C>& kids) { return kids; }

/// @brief A view a stat holds as a member: its borrowed children, read in place.
template <typename C>
const StatRefs<C>& kidsOf(const StatRefs<C>& kids) { return kids; }


/// @brief Sizes a list prop: one placeholder per child, since each item's text is a prop of the child, not of the list.
template <typename Kids>
void fillPlaceholders(Value& out, Kids& kids)
{
    out.isList = true;
    out.items.assign(kids.size(), Value{});
}

template <typename T, typename Self>
bool bindOver(uint32_t tok, Self& self, Value& out, const CallArgs& args);

/**
 * @brief Fills @p out with one item per child, each the child's own answer for @p tok.
 *
 * The answer is text for a leaf, or another list when @p tok sits deeper -- which is what lets a table nested in a
 * repeat read its own rows.
 *
 * @param tok  Name hash of the prop being read.
 * @param out  Receives the list.
 * @param kids The child stats; pointers when a registry lent them, values when an external prop returned them.
 * @return False when a child has no answer, which a caller that checked reaches() never sees.
 */
template <typename Child, typename Kids>
bool fillItems(uint32_t tok, Value& out, const CallArgs& args, Kids& kids)
{
    out.isList = true;
    out.items.clear();
    out.items.reserve(kids.size());
    for (auto& kid : kids)
    {
        Value item;
        if (!bindOver<Child>(tok, statOf(kid), item, args)) return false;
        out.items.push_back(std::move(item));
    }
    return true;
}

/**
 * @brief Answers @p tok for the list prop named @p name, whose items are @p kids.
 *
 * @return False when the stat declares @p tok of its own (a prop of its own wins at every level of nesting) or when
 *         neither its items nor anything under them declares it.
 */
template <typename T, typename Child, typename Kids>
bool bindList(uint32_t tok, uint32_t name, Value& out, const CallArgs& args, Kids&& kids)
{
    if (tok == name)
    {
        fillPlaceholders(out, kids);
        return true;
    }
    if (declares<T>(tok) || !refl::reaches<Child>(tok)) return false;
    return fillItems<Child>(tok, out, args, kids);
}

/**
 * @brief Resolves one prop of @p T against @p tok, as a format reads it.
 *
 * A leaf becomes text; a list prop becomes one placeholder per child; a prop of a list's children becomes a list
 * holding that prop from every child, which is the shape scopeOf()'s chain then narrows to the row being rendered.
 *
 * @param tok  Name hash the format asked for.
 * @param self The stat to read.
 * @param out  Receives the value.
 * @return True when prop @p I answers @p tok.
 */
template <typename T, std::size_t I, typename Self>
bool bindOne(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    constexpr std::meta::info member = refl::propTable<T>[I];
    constexpr uint32_t name = refl::propHash<T, I>;

    // A spliced member function is only valid once called, so the kind comes from the reflection, not the type.
    if constexpr (std::meta::is_function(member))
    {
        using Ret = refl::ReturnOf<member>;
        if constexpr (IsStatList<Ret>)
        {
            // Not this prop's name and not under it: nothing to call.
            if (tok != name && (declares<T>(tok) || !refl::reaches<StatListChild<Ret>>(tok))) return false;

            bool bound = false;
            const bool called = refl::callProp<member>(self, args.of(name), [&](auto&& kids) {
                bound = bindList<T, StatListChild<Ret>>(tok, name, out, args, kids);
            });
            // A prop that was not called (its parameter has no value) is still this prop's: it shows nothing.
            return called ? bound : true;
        }
        else if (tok == name)
        {
            refl::callProp<member>(self, args.of(name), [&](auto&& result) { out.text = propText(result); });
            return true;
        }
    }
    else
    {
        using Member = decltype(self.[:member:]);
        if constexpr (IsStatTraverse<Member>)
        {
            using Child = typename Member::Stat;
            auto kids = self.[:member:].get(self.registry());
            if constexpr (Member::isList) return bindList<T, Child>(tok, name, out, args, kids);
            else
            {
                if (tok == name)
                {
                    fillPlaceholders(out, kids);
                    return true;
                }
                if (declares<T>(tok) || !refl::reaches<Child>(tok)) return false;
                // One child is not a list to narrow, so its props are this stat's props.
                out.text = kids.empty() ? std::string{} : kids.front()->fetch(tok);
                return true;
            }
        }
        else if constexpr (IsStatViewMarker<Member>)
        {
            if (tok != name) return false;
            auto&& value = self.[:member:].get(self.registry());
            if constexpr (requires { value.hasValue(); })
                out.text = value.hasValue() ? propText(value.load()) : std::string{};
            else
                out.text = propText(value.load());
            return true;
        }
        else if constexpr (IsStatList<Member>)
        {
            return bindList<T, StatListChild<Member>>(tok, name, out, args, kidsOf(self.[:member:]));
        }
        else if (tok == name)
        {
            if constexpr (IsAtomic<Member>) out.text = propText(self.[:member:].load());
            else out.text = propText(self.[:member:]);
            return true;
        }
    }
    return false;
}

template <typename T, typename Self, std::size_t... Is>
bool bindEach(uint32_t tok, Self& self, Value& out, const CallArgs& args, std::index_sequence<Is...>)
{
    bool found = false;
    ((found = bindOne<T, Is>(tok, self, out, args) || found), ...);
    return found;
}

/// @brief Reads prop @p tok of @p self into @p out; false when @p self has no such prop.
template <typename T, typename Self>
bool bindOver(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    return bindEach<T>(tok, self, out, args, std::make_index_sequence<refl::propCount<T>()>{});
}

template <typename T>
bool chainUnder(uint32_t tok, std::vector<uint32_t>& out);

/**
 * @brief Records list @p name as an ancestor of @p tok when its items reach it, then descends into them.
 *
 * @param nests False for a lone child behind a traversal: its props are this stat's props, so it is not a list the
 *              interpreter ever enters, and naming it would leave the lookup looking for a frame nobody pushes.
 */
template <typename Child>
bool chainTo(uint32_t tok, uint32_t name, bool shadowed, bool nests, std::vector<uint32_t>& out)
{
    if (shadowed || !refl::reaches<Child>(tok)) return false;
    if (nests) out.push_back(name);
    chainUnder<Child>(tok, out);
    return true;
}

/// @brief Appends the lists @p tok is nested under in prop @p I of @p T, outermost first.
template <typename T, std::size_t I>
bool chainUnderOne(uint32_t tok, std::vector<uint32_t>& out)
{
    constexpr std::meta::info member = refl::propTable<T>[I];
    constexpr uint32_t name = refl::propHash<T, I>;

    // A prop the stat declares of its own is not nested under anything, which is also what bindOne() resolves first.
    const bool shadowed = tok == name || declares<T>(tok);

    // A spliced member function is only valid once called, so the kind comes from the reflection, not the type.
    if constexpr (std::meta::is_function(member))
    {
        using Ret = refl::ReturnOf<member>;
        if constexpr (!IsStatList<Ret>) return false;
        else return chainTo<StatListChild<Ret>>(tok, name, shadowed, true, out);
    }
    else
    {
        using Member = decltype(std::declval<T&>().[:member:]);
        if constexpr (IsStatTraverse<Member>)
        {
            // A lone child's props are this stat's props, so only a list of children nests tok under this name.
            return chainTo<typename Member::Stat>(tok, name, shadowed, Member::isList, out);
        }
        else if constexpr (IsStatList<Member>)
        {
            return chainTo<StatListChild<Member>>(tok, name, shadowed, true, out);
        }
        else
        {
            return false;
        }
    }
}

template <typename T, std::size_t... Is>
bool chainUnderEach(uint32_t tok, std::vector<uint32_t>& out, std::index_sequence<Is...>)
{
    bool found = false;
    ((found = chainUnderOne<T, Is>(tok, out) || found), ...);
    return found;
}

/// @brief Appends every list a prop of @p T is nested under, outermost first; nothing for a prop of T itself.
template <typename T>
bool chainUnder(uint32_t tok, std::vector<uint32_t>& out)
{
    return chainUnderEach<T>(tok, out, std::make_index_sequence<refl::propCount<T>()>{});
}

/// @brief Reads prop @p tok of @p self into @p out; false when @p self has no such prop.
template <typename T, typename Self>
bool fetchValue(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    return bindOver<T>(tok, self, out, args);
}

/// @brief The lists @p tok is nested under, outermost first.
template <typename T>
void scopeOf(uint32_t tok, std::vector<uint32_t>& out)
{
    chainUnder<T>(tok, out);
}
}

template <show::IsStat S>
ShowContext ShowContext::ofStat(S& stat)
{
    return ShowContext(&stat,
        [](uint32_t tok, void* r, const CallArgs& args, Value& out) { return show::binding::fetchValue<S>(tok, *static_cast<S*>(r), out, args); },
        [](uint32_t tok, void*, std::vector<uint32_t>& out) { show::binding::scopeOf<S>(tok, out); });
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
        [](uint32_t tok, void* r, const CallArgs&, Value& out) {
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
