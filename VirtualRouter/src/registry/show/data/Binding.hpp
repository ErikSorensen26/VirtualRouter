/**
 * @file Binding.hpp
 * @brief Turns a protocol's stat into the name -> Value lookups a format makes, with no list to keep in step.
 * @ingroup SHOW
 */

#ifndef SHOW_BINDING_HPP
#define SHOW_BINDING_HPP

#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include "registry/show/data/Context.hpp"
#include "registry/show/data/RowReaders.hpp"
#include "registry/show/data/Stat.hpp"
#include "registry/show/data/StatReflection.hpp"

namespace show
{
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
/// @brief The children a list member holds, in a form the binder can iterate: a vector or StatRefs view, as is.
template <typename C>
std::vector<C>& kidsOf(std::vector<C>& kids) { return kids; }

template <typename C>
const std::vector<C>& kidsOf(const std::vector<C>& kids) { return kids; }

/// @brief A view a stat holds as a member: its borrowed children, read in place.
template <typename C>
const StatRefs<C>& kidsOf(const StatRefs<C>& kids) { return kids; }

/// @brief Sizes a list prop: one placeholder per child, since each item's text is a prop of the child, not of the list.
template <typename Kids>
void fillPlaceholders(Value& out, Kids& kids, const CallArgs& args)
{
    out.isList = true;
    if (FlatTarget* flat = flatFor(args.flat, out))
    {
        if (flat->sink->fillEmpty(kids.size()))
        {
            flat->used = true;
            return;
        }
        flat->sink->begin(kids.size());
        for (size_t i = 0; i < kids.size(); ++i) flat->sink->push({});
        flat->sink->finish();
        flat->used = true;
        return;
    }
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
 * @param args What the format's `@N` positions named.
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
        // Built where it will live, so a long list moves no item.
        Value& item = out.items.emplace_back();
        if (!bindOver<Child>(tok, kidStat(kid), item, args)) return false;
    }
    return true;
}

/// @brief Child @p index of a list of child stats, without making a list of them.
template <typename Kids>
const void* rowAt(const void* list, size_t index)
{
    Kids& kids = *const_cast<Kids*>(static_cast<const Kids*>(list));
    return &kidStat(*(kids.begin() + static_cast<std::ptrdiff_t>(index)));
}

/// @brief Records the children of list @p name so a table can read a prop from each as it writes its row.
template <typename T, typename Child, typename Kids>
void registerRows(uint32_t name, RowSources& sources, Kids& kids)
{
    sources[name] = RowSource{&kids, kids.size(), &rowAt<std::remove_cvref_t<Kids>>, &findReaders<Child>, &declares<T>};
}

/**
 * @brief Answers @p tok for the list prop named @p name, whose items are @p kids.
 *
 * @param tok Name hash of the prop being read.
 * @param name Name hash of the list prop.
 * @param out Receives the value.
 * @param args What the format's `@N` positions named.
 * @param kids The list's items.
 * @return False when the stat declares @p tok of its own (a prop of its own wins at every level of nesting) or when
 *         neither its items nor anything under them declares it.
 */
template <typename T, typename Child, typename Kids>
bool bindList(uint32_t tok, uint32_t name, Value& out, const CallArgs& args, Kids&& kids)
{
    if (tok == name)
    {
        fillPlaceholders(out, kids, args);
        if (args.rows) registerRows<T, Child>(name, *args.rows, kids);
        return true;
    }
    if (declares<T>(tok) || !refl::reaches<Child>(tok)) return false;
    return fillItems<Child>(tok, out, args, kids);
}

/// @brief Builds the list a stat's member function returns, for ProviderCache; empty when the member could not be called.
template <std::meta::info M, typename Ret, typename Self>
struct ListBuilder
{
    Self& self;
    std::optional<std::string_view> text;

    std::optional<Ret> operator()() const
    {
        std::optional<Ret> built;
        refl::callProp<M>(self, text, [&](auto&& result) { built.emplace(std::move(result)); });
        return built;
    }
};

/// @brief Lists the children a StatTraverse member names, for ProviderCache.
template <std::meta::info M, typename Kids, typename Self>
struct TraverseBuilder
{
    Self& self;

    std::optional<Kids> operator()() const { return self.[:M:].get(self.registry()); }
};

/**
 * @brief Binds a member function: a list it returns binds like any list, any other answer is the text of its own name.
 *
 * A list is built once for the whole show when there are providers: every prop read from it finds the one built first.
 *
 * @param tok Name hash the format asked for.
 * @param self The stat to read.
 * @param out Receives the value.
 * @param args What the format's `@N` positions named.
 * @return True when this function answers @p tok.
 */
template <typename T, std::size_t I, typename Self>
bool bindFunction(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    constexpr std::meta::info member = refl::propTable<T>[I];
    constexpr uint32_t name = refl::propHash<T, I>;
    using Ret = refl::ReturnOf<member>;

    if constexpr (IsStatList<Ret>)
    {
        // Not this prop's name and not under it: nothing to call.
        if (tok != name && (declares<T>(tok) || !refl::reaches<StatListChild<Ret>>(tok))) return false;

        if (args.providers)
        {
            Ret* kids = args.providers->template obtain<Ret>(&self, name, args.of(name), ListBuilder<member, Ret, Self>{self, args.of(name)});
            // A prop that was not called (its parameter has no value) is still this prop's: it shows nothing.
            return kids ? bindList<T, StatListChild<Ret>>(tok, name, out, args, *kids) : true;
        }

        bool bound = false;
        const bool called = refl::callProp<member>(self, args.of(name), [&](auto&& kids) {
            bound = bindList<T, StatListChild<Ret>>(tok, name, out, args, kids);
        });
        // A prop that was not called (its parameter has no value) is still this prop's: it shows nothing.
        return called ? bound : true;
    }
    else
    {
        if (tok != name) return false;
        refl::callProp<member>(self, args.of(name), [&](auto&& result) { out.text = propText(result); });
        return true;
    }
}

/// @brief Binds a traversal into child registries: a list of children, or one child whose props are this stat's props.
template <typename T, std::size_t I, typename Self>
bool bindTraverse(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    constexpr std::meta::info member = refl::propTable<T>[I];
    constexpr uint32_t name = refl::propHash<T, I>;
    using Member = decltype(self.[:member:]);
    using Child = typename Member::Stat;
    using Kids = std::remove_cvref_t<decltype(self.[:member:].get(self.registry()))>;

    // The children are listed once for the whole show.
    std::optional<Kids> own;
    Kids* held = nullptr;
    if (args.providers)
        held = args.providers->template obtain<Kids>(&self, name, std::nullopt, TraverseBuilder<member, Kids, Self>{self});
    else
    {
        own.emplace(self.[:member:].get(self.registry()));
        held = &*own;
    }
    Kids& kids = *held;

    if constexpr (Member::isList) return bindList<T, Child>(tok, name, out, args, kids);
    else
    {
        if (tok == name)
        {
            fillPlaceholders(out, kids, args);
            return true;
        }
        if (declares<T>(tok) || !refl::reaches<Child>(tok)) return false;
        // One child is not a list to narrow, so its props are this stat's props; with no child they read empty.
        return kids.empty() || bindOver<Child>(tok, *kids.front(), out, args);
    }
}

/// @brief Binds a view of one config field, which reads empty when the field has no value.
template <typename T, std::size_t I, typename Self>
bool bindStatView(uint32_t tok, Self& self, Value& out)
{
    constexpr std::meta::info member = refl::propTable<T>[I];
    if (tok != refl::propHash<T, I>) return false;
    auto&& value = self.[:member:].get(self.registry());
    if constexpr (requires { value.hasValue(); })
        out.text = value.hasValue() ? propText(value.load()) : std::string{};
    else
        out.text = propText(value.load());
    return true;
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
 * @param args What the format's `@N` positions named.
 * @return True when prop @p I answers @p tok.
 */
template <typename T, std::size_t I, typename Self>
bool bindOne(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    constexpr std::meta::info member = refl::propTable<T>[I];
    constexpr uint32_t name = refl::propHash<T, I>;

    // A spliced member function is only valid once called, so the kind comes from the reflection, not the type.
    if constexpr (std::meta::is_function(member)) return bindFunction<T, I>(tok, self, out, args);
    else
    {
        using Member = decltype(self.[:member:]);
        if constexpr (IsStatTraverse<Member>) return bindTraverse<T, I>(tok, self, out, args);
        else if constexpr (IsStatViewMarker<Member>) return bindStatView<T, I>(tok, self, out);
        else if constexpr (IsStatList<Member>) return bindList<T, StatListChild<Member>>(tok, name, out, args, kidsOf(self.[:member:]));
        else
        {
            if (tok != name) return false;
            if constexpr (IsAtomic<Member>) out.text = propText(self.[:member:].load());
            else out.text = propText(self.[:member:]);
            return true;
        }
    }
}

/// @brief Reads prop @p tok of @p self into @p out; false when @p self has no such prop.
template <typename T, typename Self>
bool bindOver(uint32_t tok, Self& self, Value& out, const CallArgs& args)
{
    return forEachProp<T>([&](auto index) { return bindOne<T, decltype(index)::value>(tok, self, out, args); });
}

template <typename T>
bool chainUnder(uint32_t tok, std::vector<uint32_t>& out);

/**
 * @brief Records list @p name as an ancestor of @p tok when its items reach it, then descends into them.
 *
 * @param nests False for a lone child behind a traversal: its props are this stat's props, so it is not a list the
 *              interpreter ever enters, and naming it would leave the lookup looking for a frame nobody pushes.
 * @param tok Name hash being looked up.
 * @param name Name hash of the list.
 * @param shadowed True when the stat declares @p tok itself.
 * @param out Receives the ancestor list names.
 * @return True if the list's items reach @p tok and it is not shadowed.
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

/// @brief Appends every list a prop of @p T is nested under, outermost first; nothing for a prop of T itself.
template <typename T>
bool chainUnder(uint32_t tok, std::vector<uint32_t>& out)
{
    return forEachProp<T>([&](auto index) { return chainUnderOne<T, decltype(index)::value>(tok, out); });
}
}

/**
 * @brief A context that reads the props of a protocol's stat, which is the only thing a show may see of it.
 *
 * @tparam S A stat: a @ref StatBase or @ref StatRoot subclass.
 * @param stat The stat to read; it must outlive the context.
 * @return A context bound to @p stat.
 */
template <IsStat S>
ShowContext contextOf(S& stat)
{
    return ShowContext(&stat,
        [](uint32_t tok, void* r, const CallArgs& args, Value& out) { return binding::bindOver<S>(tok, *static_cast<S*>(r), out, args); },
        [](uint32_t tok, void*, std::vector<uint32_t>& out) { binding::chainUnder<S>(tok, out); });
}

/**
 * @brief A context that reads props from @p root through the hand-written visitor @p TREE.
 *
 * Every protocol show goes through contextOf(); this is for a caller that spells its props out by hand
 * instead (a test, or the placeholder scope a debug formatter renders against).
 *
 * @tparam TREE A type with `Root`, `visitProp(tok, root, sink)` and `scopeOf`, whose Root is the type of @p root.
 * @param root  The object the tree's fetchers read; it must outlive the context.
 * @return A context bound to @p root.
 */
template <typename TREE>
ShowContext contextOfTree(typename TREE::Root& root)
{
    return ShowContext(&root,
        [](uint32_t tok, void* r, const CallArgs& args, Value& out) {
            return TREE::visitProp(tok, *static_cast<typename TREE::Root*>(r), [&](auto&& v) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, std::vector<std::string>>)
                    toValue(std::move(v), out, args.flat);
                else
                    toValue(std::move(v), out);
            });
        },
        [](uint32_t tok, void* r, std::vector<uint32_t>& out) {
            if constexpr (requires(typename TREE::Root& root) { TREE::scopeOf(tok, root, out); })
                TREE::scopeOf(tok, *static_cast<typename TREE::Root*>(r), out);
            else
                TREE::scopeOf(tok, out);
        });
}
}

#endif // SHOW_BINDING_HPP
