/**
 * @file ShowBuilder.hpp
 * @brief The stat a show reads, and the reflection that turns its members into a name lookup.
 * @ingroup SHOW
 */

#ifndef SHOW_BUILDER_HPP
#define SHOW_BUILDER_HPP

#include <algorithm>
#include <atomic>
#include <charconv>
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
#include "registry/show/Annotations.hpp" // IWYU pragma: keep
#include "registry/ValueFormat.hpp"
#include "registry/config/ConfigTypes.hpp"
#include <Any.hpp>
#include <RCU.hpp>
#include <lockfree/UnorderedMap.hpp>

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
    /// @param item The stat; it must outlive the reference.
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

template <typename T>
struct IsOptionalT : std::false_type {};

template <typename T>
struct IsOptionalT<std::optional<T>> : std::true_type {};

/**
 * @brief The text a format reads for one prop value.
 *
 * A bool reads "true" or "false", which a format's `if=` tests; config::serializer::formatValue refuses bools on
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
    else if constexpr (IsOptionalT<std::remove_cvref_t<V>>::value) return v ? propText(*v) : std::string{};
    else return config::serializer::formatValue(v);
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
 * @brief The name -> hash -> member lookup a stat's formats read through, derived from the stat itself.
 *
 * Every public member of the stat is a prop: data members are values or traversals, and nullary non-void member
 * functions are computed props. A private member is the stat's own business, not a format's, which is why the walk
 * runs in this access context rather than unchecked(). That is the whole registration -- there is no list to keep in
 * step with the struct, so a prop that no longer exists cannot still be looked up, and one added without publishing
 * a value reads as whatever its type holds.
 */
namespace refl
{
/// @brief The type member function @p M returns, without qualifiers.
template <std::meta::info M>
using ReturnOf = std::remove_cvref_t<typename [: std::meta::return_type_of(M) :]>;

/// @brief The type of the one parameter member function @p M takes, without qualifiers; a pointer stays a pointer.
template <std::meta::info M>
using ParamOf = std::remove_cvref_t<typename [: std::meta::type_of(std::meta::parameters_of(M)[0]) :]>;

/**
 * @brief Reads @p text as a @p P, for a prop that takes the value of an `@N` the format names.
 *
 * @return False when @p text is not a @p P.
 */
template <typename P>
bool parseParam(std::string_view text, P& out)
{
    if constexpr (requires { P::tryParse(text, out); })
    {
        return P::tryParse(text, out);
    }
    else if constexpr (std::is_same_v<P, std::string>)
    {
        out = std::string(text);
        return true;
    }
    else if constexpr (std::is_integral_v<P>)
    {
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
        return error == std::errc() && end == text.data() + text.size();
    }
    else
    {
        return false;
    }
}

/**
 * @brief Calls prop @p M of @p self and hands what it returns to @p use.
 *
 * A prop that takes no parameter is called as it is. One that takes a parameter is handed the value of the `@N` the
 * format wrote, parsed as the parameter's type (for a pointer or an optional, the type it points to or holds). A pointer
 * parameter that got nothing is passed null, so the prop still answers; any other parameter, an optional included, that
 * got nothing, or text that is not its type, means the prop is not called.
 *
 * @param text What the format's `@N` named, or nothing when it named none or that position was not typed.
 * @return False when the prop was not called.
 */
template <std::meta::info M, typename Self, typename Use>
bool callProp(Self& self, std::optional<std::string_view> text, Use&& use)
{
    if constexpr (std::meta::parameters_of(M).empty())
    {
        use(self.[:M:]());
        return true;
    }
    else
    {
        using Param = ParamOf<M>;
        if constexpr (IsOptionalT<Param>::value)
        {
            typename Param::value_type value{};
            if (!text || !parseParam(*text, value)) return false;
            use(self.[:M:](Param(value)));
            return true;
        }
        else if constexpr (std::is_pointer_v<Param>)
        {
            std::remove_cv_t<std::remove_pointer_t<Param>> value{};
            if (!text)
            {
                use(self.[:M:](nullptr));
                return true;
            }
            if (!parseParam(*text, value)) return false;
            use(self.[:M:](&value));
            return true;
        }
        else
        {
            Param value{};
            if (!text || !parseParam(*text, value)) return false;
            use(self.[:M:](value));
            return true;
        }
    }
}

/// @brief True when every real member of @p E carries a `[[= show::Label{...}]]` annotation; COUNT names no member.
template <typename E>
consteval bool labelledEnum()
{
    auto members = std::meta::enumerators_of(^^E);
    if (!members.empty() && std::meta::identifier_of(members.back()) == "COUNT") members.pop_back();
    for (std::meta::info member : members)
        if (std::meta::annotations_of_with_type(member, ^^Label).empty()) return false;
    return true;
}

/// @brief Refuses a prop whose type is an enum that does not label every member; an optional or atomic unwraps first.
template <typename P>
consteval void checkPropEnum()
{
    using V = std::remove_cvref_t<P>;
    if constexpr (std::is_enum_v<V>)
        static_assert(labelledEnum<V>(),
                      "a stat prop's enum must label every member with [[= show::Label{...}]]");
    else if constexpr (IsOptionalT<V>::value) checkPropEnum<typename V::value_type>();
    else if constexpr (IsAtomic<V>) checkPropEnum<typename V::value_type>();
}

/// @brief The props @p T declares: its own public data members and its own non-void member functions that take no parameter or one.
template <typename T>
consteval std::vector<std::meta::info> propsOf()
{
    std::vector<std::meta::info> out;
    template for (constexpr std::meta::info member :
                  std::define_static_array(std::meta::members_of(^^T, std::meta::access_context::unchecked())))
    {
        if constexpr (std::meta::is_public(member) && std::meta::has_identifier(member))
        {
            if constexpr (std::meta::is_nonstatic_data_member(member))
            {
                checkPropEnum<typename [: std::meta::type_of(member) :]>();
                out.push_back(member);
            }
            else if constexpr (std::meta::is_function(member) && std::meta::parameters_of(member).size() <= 1 &&
                               std::meta::return_type_of(member) != ^^void)
            {
                checkPropEnum<typename [: std::meta::return_type_of(member) :]>();
                out.push_back(member);
            }
        }
    }
    return out;
}

/**
 * @brief True when every public data member of @p T is safe to read while the protocol writes it.
 *
 * A member is safe if nothing ever writes it after construction (const), if it is an atomic slot, or if it is a
 * registry walk (StatTraverse) or a registry value (StatView). A plain mutable member is a data race with the protocol
 * thread, so a stat that wants the guarantee asserts this on itself and the compiler refuses the member that breaks it.
 */
template <typename T>
consteval bool threadSafeMembers()
{
    for (std::meta::info member : std::meta::members_of(^^T, std::meta::access_context::unchecked()))
    {
        if (!std::meta::is_public(member)) continue;
        if (!std::meta::is_nonstatic_data_member(member)) continue;
        const std::meta::info type = std::meta::type_of(member);
        if (std::meta::is_const(type)) continue;
        if (std::meta::has_template_arguments(type))
        {
            const std::meta::info tmpl = std::meta::template_of(type);
            if (tmpl == ^^std::atomic || tmpl == ^^StatTraverse || tmpl == ^^StatView) continue;
        }
        return false;
    }
    return true;
}

/// @brief The props of @p T, materialized once per translation unit.
template <typename T>
inline constexpr auto propTable = std::define_static_array(propsOf<T>());

/// @brief Number of props @p T declares.
template <typename T>
consteval std::size_t propCount() { return propTable<T>.size(); }

/// @brief Name of prop @p i of @p T, as a format's `${name}` spells it.
template <typename T>
consteval std::string_view propName(std::size_t i) { return std::meta::identifier_of(propTable<T>[i]); }

/// @brief The name hash a format's `${name}` expression compiles to for prop @p I of @p T.
template <typename T, std::size_t I>
inline constexpr uint32_t propHash = utils::tokenHash(propName<T>(I));

/// @brief True when @p tok names a prop of @p T or of anything one of its lists yields.
template <typename T>
constexpr bool reaches(uint32_t tok);

/**
 * @brief True when prop @p I of @p T is @p tok, or is a list whose items reach it.
 *
 * A lone child behind a traversal counts as this stat's own, since there is no list to nest under.
 */
template <typename T, std::size_t I>
constexpr bool reachesOne(uint32_t tok)
{
    if (propHash<T, I> == tok) return true;

    constexpr std::meta::info member = propTable<T>[I];

    // A spliced member function is only valid once called, so the kind comes from the reflection, not the type.
    if constexpr (std::meta::is_function(member))
    {
        using Ret = ReturnOf<member>;
        if constexpr (IsStatList<Ret>) return reaches<StatListChild<Ret>>(tok);
        else return false;
    }
    else
    {
        using Member = decltype(std::declval<T&>().[:member:]);
        if constexpr (IsStatTraverse<Member>) return reaches<typename Member::Stat>(tok);
        else if constexpr (IsStatList<Member>) return reaches<StatListChild<Member>>(tok);
        else return false;
    }
}

template <typename T, std::size_t... Is>
constexpr bool reachesOver(uint32_t tok, std::index_sequence<Is...>)
{
    return (reachesOne<T, Is>(tok) || ...);
}

/// @brief True when @p tok names a prop of @p T or of anything one of its lists yields.
template <typename T>
constexpr bool reaches(uint32_t tok)
{
    return reachesOver<T>(tok, std::make_index_sequence<propCount<T>()>{});
}

/**
 * @brief Reads prop @p I into @p out when @p tok is that prop's name hash; false when it names another prop.
 *
 * A slot is loaded, a computed prop is called, and a traversal or a list of child stats reads as empty here -- its
 * items are child stats a binding reaches, not text a format interpolates.
 */
template <typename T, std::size_t I, typename Self>
bool fetchOne(uint32_t tok, Self& self, std::string& out)
{
    if (tok != propHash<T, I>) return false;

    constexpr std::meta::info member = propTable<T>[I];

    // A spliced member function is only valid once called, so the kind comes from the reflection, not the type.
    if constexpr (std::meta::is_function(member))
    {
        // A list of child stats is not text: the name is this stat's, but its items belong to a binding.
        if constexpr (IsStatList<ReturnOf<member>>) return true;
        else callProp<member>(self, std::nullopt, [&](auto&& result) { out = propText(result); });
    }
    else
    {
        using Member = decltype(self.[:member:]);
        if constexpr (IsStatTraverse<Member>)
        {
            // A list of child stats is not text; its items belong to a binding.
        }
        else if constexpr (IsStatViewMarker<Member>)
        {
            auto&& value = self.[:member:].get(self.registry());
            if constexpr (requires { value.hasValue(); })
                out = value.hasValue() ? propText(value.load()) : std::string{};
            else
                out = propText(value.load());
        }
        else if constexpr (IsAtomic<Member>)
            out = propText(self.[:member:].load());
        else if constexpr (!IsStatList<Member>)
            out = propText(self.[:member:]);
    }
    return true;
}

template <typename T, typename Self, std::size_t... Is>
std::string fetchOver(uint32_t tok, Self& self, std::index_sequence<Is...>)
{
    std::string out;
    (fetchOne<T, Is>(tok, self, out) || ...);
    return out;
}

/**
 * @brief Reads the prop @p tok names out of @p self.
 *
 * @param tok  Name hash of the prop, as a format's `${...}` expression compiles to.
 * @param self The stat to read.
 * @return The prop's text, or empty when @p tok names no prop of @p T.
 */
template <typename T, typename Self>
std::string fetch(uint32_t tok, Self& self)
{
    return fetchOver<T>(tok, self, std::make_index_sequence<propCount<T>()>{});
}
} // namespace refl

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
} // namespace show

#endif // SHOW_BUILDER_HPP
