/**
 * @file OwnerStat.hpp
 * @brief How an owner's `[[= show::Statistic{}]]` member is found, light enough for the registries to include.
 * @ingroup SHOW
 */

#ifndef SHOW_OWNER_STAT_HPP
#define SHOW_OWNER_STAT_HPP

#include <meta>
#include <type_traits>

#include "registry/show/data/Statistic.hpp" // IWYU pragma: keep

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

/// @brief True when @p T is a complete class with a member marked `[[= show::Statistic{}]]`.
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
}

#endif // SHOW_OWNER_STAT_HPP
