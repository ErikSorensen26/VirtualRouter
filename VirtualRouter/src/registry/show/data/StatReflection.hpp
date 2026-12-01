/**
 * @file StatReflection.hpp
 * @brief Reflection that turns a stat's public members into the name lookup its formats read through.
 * @ingroup SHOW
 */

#ifndef SHOW_STAT_REFLECTION_HPP
#define SHOW_STAT_REFLECTION_HPP

#include <charconv>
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
#include "utils/text/TextAnnotations.hpp"
#include "registry/show/data/Stat.hpp"

namespace show
{
/**
 * @brief The name -> hash -> member lookup a stat's formats read through, derived from the stat itself.
 *
 * Every public member of the stat is a prop: data members are values or traversals, and non-void member functions
 * taking at most one parameter are computed props, virtual ones excepted: those belong to an interface the stat
 * implements. A private member is the stat's own business, not a format's.
 * That is the whole registration -- there is no list to keep in step with the struct, so a prop that no longer
 * exists cannot still be looked up, and one added without publishing a value reads as whatever its type holds.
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
 * @param text Text to parse.
 * @param out Receives the value.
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
 * @param self The stat to call on.
 * @param use Receives the result.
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
        if constexpr (utils::IsOptional<Param>::value)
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

/// @brief True when every member of @p E carries a `[[= utils::Label{...}]]` annotation.
template <typename E>
consteval bool labelledEnum()
{
    for (std::meta::info member : std::meta::enumerators_of(^^E))
        if (std::meta::annotations_of_with_type(member, ^^utils::Label).empty()) return false;
    return true;
}

/// @brief Refuses a prop whose type is an enum that does not label every member; an optional or atomic unwraps first.
template <typename P>
consteval void checkPropEnum()
{
    using V = std::remove_cvref_t<P>;
    if constexpr (std::is_enum_v<V>)
        static_assert(labelledEnum<V>(),
                      "a stat prop's enum must label every member with [[= utils::Label{...}]]");
    else if constexpr (utils::IsOptional<V>::value) checkPropEnum<typename V::value_type>();
    else if constexpr (IsAtomic<V>) checkPropEnum<typename V::value_type>();
}

/// @brief The props @p T declares: its own public data members and its own non-void, non-virtual member functions that take no parameter or one.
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
            else if constexpr (std::meta::is_function(member) && !std::meta::is_virtual(member) &&
                               std::meta::parameters_of(member).size() <= 1 &&
                               std::meta::return_type_of(member) != (^^void))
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
 *
 * @return True if every public data member qualifies.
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
 *
 * @param tok Name hash being looked up.
 * @return True if the prop is @p tok or reaches it.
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
 *
 * @param tok Name hash being looked up.
 * @param self The stat to read.
 * @param out Receives the text.
 * @return True when @p tok names prop @p I.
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
} // namespace show

#endif // SHOW_STAT_REFLECTION_HPP
