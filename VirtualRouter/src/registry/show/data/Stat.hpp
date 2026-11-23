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

#include "utils/TokenHash.hpp"
#include "utils/TypeTraits.hpp"
#include "registry/show/data/Statistic.hpp" // IWYU pragma: keep
#include "utils/text/TextAnnotations.hpp" // IWYU pragma: keep
#include "utils/text/ValueText.hpp"
#include "registry/config/ConfigTypes.hpp"
#include "utils/Any.hpp"
#include "utils/RCU.hpp"

namespace show
{
/// @brief The member of @p T marked `[[= show::Statistic{}]]`, or a null reflection when there is none.
template <typename T>
consteval std::meta::info statMetaOf()
{
    // unchecked() + is_public rather than current(): clang-p2996 crashes on current() when this template comes from a PCH/preamble (clangd).
    for (std::meta::info m : std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()))
        if (std::meta::is_public(m) && !std::meta::annotations_of_with_type(m, ^^Statistic).empty())
            return m;
    return std::meta::info{};
}

/// @brief True when @p T is a complete class with a member marked `[[= show::Statistic{}]]`; a pointer to a stat is not one, which matters because ADL offers statOf() a child stat's pointer.
template <typename T>
concept HasStat = std::is_class_v<T> && requires { sizeof(T); } && (statMetaOf<T>() != std::meta::info{});

/// @brief The member's own type: a stat is held by value, so the marker's slot is the stat itself.
template <typename M>
struct StatSlot
{
    using type = M;
    static M& get(M& member) { return member; }
};

/// @brief The slot type of the member @p T marks.
template <HasStat T>
using StatSlotOf = StatSlot<typename [: std::meta::remove_cvref(std::meta::type_of(statMetaOf<T>())) :]>;

/// @brief The type of the stat @p T publishes.
template <HasStat T>
using StatType = typename StatSlotOf<T>::type;

/// @brief The stat @p owner publishes.
template <HasStat T>
StatType<T>& statOf(T& owner)
{
    return StatSlotOf<T>::get(owner.[: statMetaOf<T>() :]);
}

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

/// @brief The protocol object owning registry @p Reg, as that registry's context records it; null while the registry has no live owner.
template <typename Reg>
typename Reg::ContextType* travOwner(Reg& reg)
{
    return utils::Any::cast<typename Reg::ContextType*>(reg.context());
}

/**
 * @brief The child stats behind a config registry field: the stat of every child registry the field holds.
 *
 * A StatRoot member names a field of the stat's own registry, e.g.
 * `StatTraverse<&config::GlobalRegistry::INTERFACE> interfaces;`. The binding calls get(registry()), so the children
 * are read live from the registries the field owns and the stat stores no pointers of its own. A field holding a list
 * of registries is a list prop; a field holding one registry folds that child's props into this stat's scope, since
 * there is no list to narrow. A child whose registry has no live owner yet, or an unset optional child, is skipped.
 *
 * Only valid inside a StatRoot: @p T names a field of its registry, and get() needs that registry to read through.
 *
 * @tparam T Pointer to a field of the stat's registry holding one child registry or a list of them.
 */
template <auto T>
struct StatTraverse
{
    using Registry = MemberRegistry<T>;                     ///< The registry @p T is a field of.
    using Field = typename Registry::template FieldType<T>; ///< The field @p T names.
    static_assert(config::IsRefContainer<Field> || config::IsOptionalRefContainer<Field> || config::IsOwnedListField<Field>,
                  "a StatTraverse names a registry ref or an owned list of registries");
    using Child = typename Field::type;                     ///< The registry the field holds.
    using Owner = typename Child::ContextType;              ///< The object owning a child registry.
    static_assert(show::HasStat<Owner>, "a StatTraverse field's registry context must carry a [[= show::Statistic{}]] member");
    using Stat = show::StatType<Owner>;                     ///< The stat the owning object publishes.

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

        std::vector<Stat*> out;
        auto&& field = r.template get<T>();
        if constexpr (isList)
        {
            for (auto& [key, child] : field.get())
                if (auto* owner = travOwner(*child)) out.push_back(&show::statOf(*owner));
        }
        else
        {
            if constexpr (config::IsOptionalRefContainer<Field>)
            {
                if (!field.hasValue()) return out;
            }
            if (auto* owner = travOwner(field.get())) out.push_back(&show::statOf(*owner));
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
template <auto T>
struct IsStatTraverseT<StatTraverse<T>> : std::true_type {};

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

namespace refl
{
// Defined in StatReflection.hpp, which is included below.
template <typename T, typename Self>
std::string fetch(uint32_t tok, Self& self);
}

/**
 * @brief Base of a show stat: the fetch() a format's lookups go through.
 *
 * @tparam Derived The stat itself, so fetch() can reflect the members the derived class declares -- a base's
 *                 members are not props, which is what keeps the registry reference out of the lookup.
 */
template <typename Derived>
class StatBase : public StatFlag
{
public:
    /**
     * @brief Reads the prop a format's `${...}` expression names.
     *
     * @param s The name, as the interpreter hands it over.
     * @return The prop's text, or empty when @p s names no prop of this stat.
     */
    std::string fetch(std::string_view& s) { return refl::fetch<Derived>(utils::tokenHash(s), self()); }

    /**
     * @brief Reads the prop @p tok names, for a caller that already holds the hash.
     *
     * @param tok Name hash of the prop, as a format's `${...}` expression compiles to.
     * @return The prop's text, or empty when @p tok names no prop of this stat.
     */
    std::string fetch(uint32_t tok) { return refl::fetch<Derived>(tok, self()); }

private:
    Derived& self() { return static_cast<Derived&>(*this); }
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

// Defines the refl lookups, which need the model above.
#include "registry/show/data/StatReflection.hpp" // IWYU pragma: export

#endif // SHOW_STAT_HPP
