/**
 * @file Stat.hpp
 * @brief The stat object model a show reads: stat bases, traversals into registries and live row lists.
 * @ingroup SHOW
 */

#ifndef SHOW_STAT_HPP
#define SHOW_STAT_HPP

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "utils/TypeTraits.hpp"
#include "registry/show/data/OwnerStat.hpp" // IWYU pragma: export
#include "utils/text/TextAnnotations.hpp" // IWYU pragma: keep
#include "utils/text/ValueText.hpp"
#include "registry/config/ConfigTypes.hpp"
#include "utils/Any.hpp"
#include "utils/RCU.hpp"

namespace show
{
/// @brief spread() adapter for one listed context type: hands @p f the bound owner's stat; false when @p T publishes none.
template <typename T, typename F>
inline constexpr auto visitOwnerStat = [](T& owner, F* f)
{
    // HasStat is false for an incomplete type, which would silently skip it.
    static_assert(requires { sizeof(T); }, "a listed context type must be complete where its stat is read");
    if constexpr (HasStat<T>) return static_cast<bool>((*f)(show::statOf(owner)));
    else return false;
};

/// @brief The lookup over the types of a Contexts::Ctxs tuple.
template <typename Tuple>
struct ContextVisit;

template <typename... Ts>
struct ContextVisit<std::tuple<Ts...>>
{
    template <typename F>
    static bool stat(config::Context& ctx, F&& f)
    {
        return config::spread<bool, visitOwnerStat<Ts, std::remove_reference_t<F>>...>()(ctx, &f);
    }
};

/**
 * @brief Checks @p reg's context against every type of its ContextTypes and calls @p f with the matching owner's stat.
 *
 * @param reg The registry whose context is read.
 * @param f   Called with the stat; returns whether it used it.
 * @return What @p f returned; false when no listed type is bound or the bound one publishes no stat.
 */
template <typename Reg, typename F>
bool visitContextStat(Reg& reg, F&& f)
{
    return ContextVisit<typename Reg::ContextTypes::Ctxs>::stat(reg.context(), std::forward<F>(f));
}

/// @brief True when a type of a Contexts::Ctxs tuple publishes a stat.
template <typename Tuple>
inline constexpr bool listsStatOwner = false;
template <typename... Ts>
inline constexpr bool listsStatOwner<std::tuple<Ts...>> = (HasStat<Ts> || ...);

/// @brief The type of a Contexts::Ctxs tuple holding exactly one.
template <typename Tuple>
struct SoleContextT;
template <typename T>
struct SoleContextT<std::tuple<T>> { using type = T; };

/// @brief The class a pointer-to-member belongs to; the registry a StatTraverse/StatView member names a field of.
template <typename M>
struct MemberOwner;
template <typename C, typename F>
struct MemberOwner<F C::*>
{
    using type = C;
};

/// @brief The registry a StatTraverse/StatView marker's field belongs to.
template <auto T>
using MemberRegistry = typename MemberOwner<decltype(T)>::type;

/// @brief The object owning registry @p Reg, which lists one context type; null while the registry has no live owner.
template <typename Reg>
typename SoleContextT<typename Reg::ContextTypes::Ctxs>::type* travOwner(Reg& reg)
{
    return utils::Any::cast<typename SoleContextT<typename Reg::ContextTypes::Ctxs>::type*>(reg.context());
}

/**
 * @brief The child stats behind a config registry field: the stat of every child registry the field holds.
 *
 * A StatRoot member names a field of the stat's own registry and the stat its children publish, e.g.
 * `StatTraverse<&config::EigrpRegistry::AF_INTERFACE, Interface> interfaces;`. The binding calls get(registry()), so the children
 * are read live from the registries the field owns and the stat stores no pointers of its own. A field holding a list
 * of registries is a list prop; a field holding one registry folds that child's props into this stat's scope, since
 * there is no list to narrow. A child whose registry has no live owner yet, or an unset optional child, is skipped.
 *
 * Only valid inside a StatRoot: @p T names a field of its registry, and get() needs that registry to read through.
 *
 * @tparam T         Pointer to a field of the stat's registry holding one child registry or a list of them.
 * @tparam ChildStat The stat the owners of those child registries publish; their headers are only needed where get() is used.
 */
template <auto T, typename ChildStat>
struct StatTraverse
{
    using Registry = MemberRegistry<T>;                     ///< The registry @p T is a field of.
    using Field = typename Registry::template FieldType<T>; ///< The field @p T names.
    static_assert(config::IsRefContainer<Field> || config::IsOptionalRefContainer<Field> || config::IsOwnedListField<Field>,
                  "a StatTraverse names a registry ref or an owned list of registries");
    using Child = typename Field::type;                     ///< The registry the field holds.
    using Stat = ChildStat;                                 ///< The stat a child's owner publishes.

    /// @brief True when the field holds a list of child registries rather than one.
    static constexpr bool isList = config::IsOwnedListField<Field>;

    /**
     * @brief The stats of every child the field holds, in registry order; empty while an optional child is unset.
     * @param r The stat's registry, normally @c registry().
     * @return The child stats; at most one when the field holds a single registry.
     */
    template <typename R>
    std::vector<Stat*> get(R& r) const
    {
        static_assert(std::is_same_v<std::remove_cvref_t<R>, Registry>, "a StatTraverse names a field of the stat's own registry");
        static_assert(requires { typename Child::ContextTypes; }, "a StatTraverse field's registry must declare its ContextTypes");
        static_assert(listsStatOwner<typename Child::ContextTypes::Ctxs>,
                      "a StatTraverse field's registry must list a context type with a [[= show::Statistic{}]] member");

        std::vector<Stat*> out;
        auto add = [&out](auto& child) {
            show::visitContextStat(child, [&out](Stat& stat) {
                out.push_back(&stat);
                return true;
            });
        };
        auto&& field = r.template get<T>();
        if constexpr (isList)
        {
            for (auto& [key, child] : field.get())
                add(*child);
        }
        else
        {
            if constexpr (config::IsOptionalRefContainer<Field>)
            {
                if (!field.hasValue()) return out;
            }
            add(field.get());
        }
        return out;
    }
};

/**
 * @brief A prop read out of one config registry field: the registry's own handle on that value.
 *
 * A StatRoot member names a field of the stat's own registry, e.g.
 * `StatView<&config::InterfaceRegistry::MTU> if_mtu;`. get(registry()) returns exactly what the registry's get()
 * returns, so the value is read live and the stat stores nothing; an unset optional field reads as empty.
 *
 * Only valid inside a StatRoot: get() needs the stat's registry to read through.
 *
 * @tparam T Pointer to a field of the stat's registry.
 */
template <auto T>
struct StatView
{
    using Registry = MemberRegistry<T>;                     ///< The registry @p T is a field of.
    using Field = typename Registry::template FieldType<T>; ///< The field @p T names.

    /**
     * @brief The registry's handle on the field @p T names.
     * @param r The stat's registry, normally @c registry().
     * @return An accessor by value, or the field itself for a child registry.
     */
    template <typename R>
    decltype(auto) get(R& r) const
    {
        static_assert(std::is_same_v<std::remove_cvref_t<R>, Registry>, "a StatView names a field of the stat's own registry");
        return r.template get<T>();
    }
};

template <typename T>
struct IsStatTraverseT : std::false_type {};
template <auto T, typename C>
struct IsStatTraverseT<StatTraverse<T, C>> : std::true_type {};

/// @brief True when @p T is a StatTraverse member marker.
template <typename T>
inline constexpr bool IsStatTraverse = IsStatTraverseT<std::remove_cvref_t<T>>::value;

template <typename T>
struct IsStatViewMarkerT : std::false_type {};
template <auto T>
struct IsStatViewMarkerT<StatView<T>> : std::true_type {};

/// @brief True when @p T is a StatView member marker.
template <typename T>
inline constexpr bool IsStatViewMarker = IsStatViewMarkerT<std::remove_cvref_t<T>>::value;

/// @brief A non-null reference: an element only buildable from a C&, unwrapping to one. A container cannot hold C& itself.
template <typename C>
class StatRef
{
public:
    /// @brief Refers to @p item, which must outlive the reference.
    explicit StatRef(C& item) : target(&item) {}

    /// @brief The stat referred to.
    C& get() const { return *target; }

    operator C&() const { return *target; }

private:
    C* target;
};

template <typename T>
struct IsStatRefT : std::false_type {};
template <typename C>
struct IsStatRefT<StatRef<C>> : std::true_type {};

/// @brief True when @p T is the non-null reference a borrowed view holds.
template <typename T>
inline constexpr bool IsStatRef = IsStatRefT<std::remove_cvref_t<T>>::value;

/**
 * @brief The child stats a prop borrows in place: references, never copies.
 *
 * The view holds an RCU read guard for its whole life, so a protocol that unlists a child and retires it through
 * utils::RCU cannot free it while a show still reads it. Build it from the protocol's lock-free index, sort it if the
 * format wants an order, and return it; the guard moves with it.
 *
 * @warning Must be created, used and destroyed on one thread (the guard's rule), and the thread must not retire
 *          anything while it holds one.
 *
 * @tparam C The child stat type.
 */
template <typename C>
class StatRefs
{
public:
    StatRefs() = default;
    StatRefs(StatRefs&&) noexcept = default;
    StatRefs& operator=(StatRefs&&) noexcept = default;
    StatRefs(const StatRefs&) = delete;
    StatRefs& operator=(const StatRefs&) = delete;

    /**
     * @brief Lists @p item; it must stay alive until an RCU grace period after the protocol unlists it.
     * @param item The child stat.
     */
    void push_back(C& item) { items.emplace_back(item); }

    /**
     * @brief Orders the items, leaving every child where it lives.
     * @param less Strict weak order on `const C*`.
     */
    template <typename Less>
    void sort(Less less)
    {
        std::ranges::sort(items, [&less](const StatRef<C>& a, const StatRef<C>& b) { return less(&a.get(), &b.get()); });
    }

    size_t size() const { return items.size(); }
    auto begin() const { return items.begin(); }
    auto end() const { return items.end(); }

private:
    utils::RCU::Guard guard; ///< Declared first: held before any child is read and released after the last.
    std::vector<StatRef<C>> items;
};

template <typename T>
struct IsAtomicT : std::false_type {};

template <typename T>
struct IsAtomicT<std::atomic<T>> : std::true_type {};

/// @brief True when @p T is an atomic slot the protocol publishes into, rather than a traversal or a computed prop.
template <typename T>
inline constexpr bool IsAtomic = IsAtomicT<T>::value;

/**
 * @brief The text a format reads for one prop value.
 *
 * A bool reads "true" or "false", which a format's `if=` tests; utils::formatValue refuses bools on
 * purpose, since a config bool is written as a keyword. An unset std::optional reads as empty text, which `if=` tests
 * as false: a prop with nothing to report (no gateway, no next hop) is absent, not an unspecified address. Everything
 * else is formatValue's text.
 *
 * @param v The prop's value.
 * @return Its text.
 */
template <typename V>
std::string propText(const V& v)
{
    if constexpr (std::is_same_v<std::remove_cvref_t<V>, bool>) return v ? "true" : "false";
    else if constexpr (utils::IsOptional<std::remove_cvref_t<V>>::value) return v ? propText(*v) : std::string{};
    else return utils::formatValue(v);
}

/// @brief Empty base marking a type as a show stat, so a binding can detect one without naming its registry.
struct StatFlag {};

/// @brief True for any StatRoot subclass.
template <typename T>
concept IsStat = std::derived_from<T, StatFlag>;

/**
 * @brief The child stats a list prop yields, for the two ways a stat can express one.
 *
 * A StatTraverse member reads them out of the registry field it names (see IsStatTraverse); a container member or an
 * external member function holds or returns them, which is how a protocol publishes a list of things that are not
 * registries (a neighbor table, a port table).
 */
template <typename M>
struct StatListT { static constexpr bool isList = false; };

template <typename C>
struct StatListT<std::vector<C>> { static constexpr bool isList = IsStat<C>; using Child = C; };

template <typename C>
struct StatListT<StatRefs<C>> { static constexpr bool isList = IsStat<C>; using Child = C; };

/// @brief True when @p M names a list of child stats rather than a value.
template <typename M>
inline constexpr bool IsStatList = StatListT<std::remove_cvref_t<M>>::isList;

/// @brief The child stat type a list prop @p M yields.
template <typename M>
using StatListChild = typename StatListT<std::remove_cvref_t<M>>::Child;

/**
 * @brief Base of a show stat; refl::propsOf() reflects only the members the derived struct declares.
 *
 * @tparam Derived The stat itself.
 */
template <typename Derived>
class StatBase : public StatFlag
{
};

/**
 * @brief Base of a protocol's stat: what @ref StatBase gives, plus the registry its traversals read.
 *
 * @tparam Derived The stat itself; see @ref StatBase.
 * @tparam R       The registry the stat belongs to.
 */
template <typename Derived, typename R>
class StatRoot : public StatBase<Derived>
{
public:
    using Registry = R;

    explicit StatRoot(R& registry) : reg(registry) {}

    /// @brief The registry this stat's traversals read. Not a prop: props are the derived class's members only.
    R& registry() const { return reg; }

protected:
    R& reg;
};

/// @brief A VRF's name as a show prints it: the default VRF is stored as "" and printed as "default".
inline std::string vrfLabel(const std::string& name)
{
    return name.empty() ? "default" : name;
}

/// @brief Whole seconds since @p sinceTicks (steady_clock ticks), read now; 0 when @p sinceTicks is 0, meaning "not up".
inline uint64_t secondsSince(int64_t sinceTicks)
{
    if (sinceTicks == 0) return 0;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::duration(now - sinceTicks)).count());
}
} // namespace show

namespace show::none
{
/**
 * @brief The stat of a show whose feature the router does not have.
 *
 * It has no props, so every `${...}` of the format reads empty and every list is empty: the format prints the state it
 * defines for having nothing to show ("No ... configured") instead of the command being refused.
 */
struct Stat : StatBase<Stat>
{
};
} // namespace show::none

#endif // SHOW_STAT_HPP
