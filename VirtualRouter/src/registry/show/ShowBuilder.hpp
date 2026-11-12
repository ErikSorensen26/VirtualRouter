/**
 * @file ShowBuilder.hpp
 * @brief The stat a show reads, and the reflection that turns its members into a name lookup.
 * @ingroup SHOW
 */

#ifndef SHOW_BUILDER_HPP
#define SHOW_BUILDER_HPP

#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <meta>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "utils/TokenHash.hpp"
#include "registry/serializer/ValueFormat.hpp"
#include "registry/config/ConfigTypes.hpp"
#include "registry/config/ConfigReference.hpp"
#include <Any.hpp>

namespace show
{
/// TODO add doxy
struct Statistic {};

/// TODO add doxy
template <typename T>
consteval std::meta::info statMetaOf()
{
    for (std::meta::info m : std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::current()))
        if (!std::meta::annotations_of_with_type(m, ^^Statistic).empty())
            return m;
    return std::meta::info{};
}

/// TODO add doxy comment
template <typename T>
concept HasStat = requires { sizeof(T); } && (statMetaOf<T>() != std::meta::info{});

/// TODO add doxy comment
template <HasStat T>
using StatType = [: std::meta::type_of(statMetaOf<T>()) :];

/// TODO add doxy comment
template <HasStat T>
StatType<T>& statOf(T& owner)
{
    return owner.[: statMetaOf<T>() :];
}


/**
 * @brief A table of child stats the protocol publishes for a show to read.
 *
 * The table is replaced whole, never edited in place: a writer builds the next list and swaps it in, a reader takes
 * one pointer to the list as it stood and iterates that. Entries are shared, so one removed while a show is reading
 * stays alive until that show lets go of it, which is what makes the iteration safe against the writer dropping a row.
 * Writers take a mutex among themselves; readers take nothing.
 *
 * @tparam C The child stat type.
 */
template <typename C>
class StatList
{
public:
    using Items = std::vector<std::shared_ptr<C>>;

    /// @brief The table as it stood when taken; keeps every entry alive while held.
    struct View
    {
        std::shared_ptr<const Items> keep;

        size_t size() const { return keep->size(); }
        auto begin() const { return keep->begin(); }
        auto end() const { return keep->end(); }
    };

    /// @brief The table as it stands now.
    View items() const { return View{list.load()}; }

    /**
     * @brief Publishes @p item as the newest entry.
     * @return The order @p item arrived in, counting from 0.
     */
    uint32_t push_front(std::shared_ptr<C> item)
    {
        std::lock_guard<std::mutex> lock(writers);
        std::shared_ptr<const Items> cur = list.load();
        auto next = std::make_shared<Items>();
        next->reserve(cur->size() + 1);
        next->push_back(std::move(item));
        next->insert(next->end(), cur->begin(), cur->end());
        list.store(std::shared_ptr<const Items>(std::move(next)));
        return arrivals++;
    }

    /// @brief Withdraws @p item; a no-op when it is not published.
    void remove(const std::shared_ptr<C>& item)
    {
        std::lock_guard<std::mutex> lock(writers);
        std::shared_ptr<const Items> cur = list.load();
        auto next = std::make_shared<Items>();
        next->reserve(cur->size());
        for (const auto& entry : *cur)
            if (entry != item) next->push_back(entry);
        if (next->size() == cur->size()) return;
        list.store(std::shared_ptr<const Items>(std::move(next)));
    }

private:
    std::atomic<std::shared_ptr<const Items>> list{std::make_shared<const Items>()};
    std::mutex writers;
    uint32_t arrivals = 0;
};

template <typename R, auto FIELD>
struct Traverse;

template <typename T>
struct IsAtomicT : std::false_type {};

template <typename T>
struct IsAtomicT<std::atomic<T>> : std::true_type {};

/// @brief True when @p T is an atomic slot the protocol publishes into, rather than a traversal or a computed prop.
template <typename T>
inline constexpr bool IsAtomic = IsAtomicT<T>::value;

/// @brief The protocol object owning registry @p Reg, as that registry's context records it.
template <typename Reg>
typename Reg::ContextType& travOwner(Reg& reg)
{
    return *utils::Any::cast<typename Reg::ContextType*>(reg.context());
}

/**
 * @brief The child stats behind config field @p FIELD of registry @p R.
 *
 * A stat names the field, not the walk: the field already says whether it holds one child registry or a list of
 * them, and the child registry already says where its stat lives. Both cases read through entries(), so a show
 * does not care which one it found.
 *
 * @tparam R     The registry the field belongs to.
 * @tparam FIELD The field id, e.g. `config::Eigrp::NEIGHBOR`.
 */
template <typename R, auto FIELD>
struct Traverse
{
    using Field = typename R::template FieldTypeAt<FIELD>;
    static_assert(config::IsRefContainer<Field> || config::IsOptionalRefContainer<Field> ||
                  config::IsOwnedListField<Field>,
        "a Traverse names a registry ref or an owned list of registries");
    using Child = typename Field::type;
    using Owner = typename Child::ContextType;
    static_assert(HasStat<Owner>,
                  "a Traverse field's registry context must be a protocol with a [[= show::Statistic{}]] member");
    using Stat = StatType<Owner>;

    /// @brief True when the field holds a list of child registries rather than one.
    static constexpr bool isList = config::IsOwnedListField<Field>;

    static std::vector<Stat*> entries(R& reg)
    {
        std::vector<Stat*> out;
        if constexpr (isList)
            for (auto& [key, child] : reg.template get<FIELD>().get())
                out.push_back(&statOf(travOwner(*child)));
        else
            out.push_back(&statOf(travOwner(reg.template get<FIELD>().get())));
        return out;
    }
};

template <typename T>
struct IsTraverseT : std::false_type {};
template <typename R, auto FIELD>
struct IsTraverseT<Traverse<R, FIELD>> : std::true_type {};

/// @brief True when @p T walks child registries rather than holding a value.
template <typename T>
inline constexpr bool IsTraverse = IsTraverseT<T>::value;

/// @brief Empty base marking a type as a show stat, so a binding can detect one without naming its registry.
struct StatFlag {};

/// @brief True for any StatRoot subclass.
template <typename T>
concept IsStat = std::derived_from<T, StatFlag>;

/**
 * @brief The child stats a list prop yields, for the two ways a stat can express one.
 *
 * A Traverse reads them out of the registry field it names; an external member function returns them, which is how a
 * protocol publishes a list of things that are not registries (a neighbor table, a port table).
 */
template <typename M>
struct StatListT { static constexpr bool isList = false; };

template <typename R, auto FIELD>
struct StatListT<Traverse<R, FIELD>>
{
    static constexpr bool isList = true;
    using Child = typename Traverse<R, FIELD>::Stat;
};

template <typename C>
struct StatListT<std::vector<C>> { static constexpr bool isList = IsStat<C>; using Child = C; };

template <typename C>
struct StatListT<StatList<C>> { static constexpr bool isList = IsStat<C>; using Child = C; };

/// @brief True when @p M names a list of child stats rather than a value.
template <typename M>
inline constexpr bool IsStatList = StatListT<M>::isList;

/// @brief The child stat type a list prop @p M yields.
template <typename M>
using StatListChild = typename StatListT<M>::Child;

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
/// @brief The props @p T declares: its own public data members and its own nullary, non-void member functions.
template <typename T>
consteval std::vector<std::meta::info> propsOf()
{
    std::vector<std::meta::info> out;
    for (std::meta::info member : std::meta::members_of(^^T, std::meta::access_context::current()))
    {
        if (!std::meta::has_identifier(member)) continue;
        if (std::meta::is_nonstatic_data_member(member))
        {
            out.push_back(member);
            continue;
        }
        if (std::meta::is_function(member) && std::meta::parameters_of(member).empty() &&
            std::meta::return_type_of(member) != ^^void)
            out.push_back(member);
    }
    return out;
}

/**
 * @brief True when every public data member of @p T is safe to read while the protocol writes it.
 *
 * A member is safe if nothing ever writes it after construction (const), if it is an atomic slot, or if
 * it is a published table (StatList). A plain mutable member is a data race with the protocol thread, so a stat that
 * wants the guarantee asserts this on itself and the compiler refuses the member that breaks it.
 */
template <typename T>
consteval bool threadSafeMembers()
{
    for (std::meta::info member : std::meta::members_of(^^T, std::meta::access_context::current()))
    {
        if (!std::meta::is_nonstatic_data_member(member)) continue;
        const std::meta::info type = std::meta::type_of(member);
        if (std::meta::is_const(type)) continue;
        if (std::meta::has_template_arguments(type))
        {
            const std::meta::info tmpl = std::meta::template_of(type);
            if (tmpl == ^^std::atomic || tmpl == ^^StatList) continue;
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
        using Ret = std::remove_cvref_t<decltype(std::declval<T&>().[:member:]())>;
        if constexpr (IsStatList<Ret>) return reaches<StatListChild<Ret>>(tok);
        else return false;
    }
    else
    {
        using Member = decltype(std::declval<T&>().[:member:]);
        if constexpr (IsTraverse<Member>) return reaches<typename Member::Stat>(tok);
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
        if constexpr (IsStatList<std::remove_cvref_t<decltype(self.[:member:]())>>) return true;
        else out = config::serializer::formatValue(self.[:member:]());
    }
    else
    {
        using Member = decltype(self.[:member:]);
        if constexpr (IsAtomic<Member>)
            out = config::serializer::formatValue(self.[:member:].load());
        else if constexpr (!IsTraverse<Member> && !IsStatList<Member>)
            out = config::serializer::formatValue(self.[:member:]);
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

    /// @brief Names a traversal of @p FIELD without repeating the registry at each member.
    template <auto FIELD> using Traverse = show::Traverse<R, FIELD>;

    explicit StatRoot(R& registry) : reg(registry) {}

    /// @brief The registry this stat's traversals read. Not a prop: props are the derived class's members only.
    R& registry() const { return reg; }

protected:
    R& reg;
};
} // namespace show

#endif // SHOW_BUILDER_HPP
