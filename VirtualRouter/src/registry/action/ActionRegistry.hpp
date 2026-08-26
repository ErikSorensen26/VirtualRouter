/**
 * @file ActionRegistry.hpp
 * @brief Base type for a group of action entries, indexed by an enum.
 * @ingroup ACTION
 *
 * Mirrors ConfigRegistry without the storage half: a hashed name table (see
 * ActionTable.hpp) plus, per entry, either a terminal Action or a Traversal.
 */

#ifndef ACTION_REGISTRY_HPP
#define ACTION_REGISTRY_HPP

#include <tuple>
#include <cstddef>
#include "registry/action/ActionTypes.hpp"

namespace action
{
/**
 * @brief Empty base tag that identifies a type as a `ActionRegistry` specialization.
 *
 * All `ActionRegistry<ENUM, Fields...>` instances inherit from this struct so that
 * the `IsActionRegistry` concept can detect them without depending on the full
 * template parameter list.
 */
struct ConfigRegistryFlag {};

template <typename T>
concept IsActionRegistry = 
    std::derived_from<T, ConfigRegistryFlag>;
/**
 * @brief A group of action entries sharing one enum.
 * @tparam ENUM    Enum naming this group's entries, COUNT-terminated.
 * @tparam Entries One @ref Action or @ref Traversal per enum value.
 */
template <typename ENUM, typename... Entries>
class ActionRegistry
{
public:
    static_assert(sizeof...(Entries) == static_cast<size_t>(ENUM::COUNT),
        "One entry per enum value, COUNT excluded.");
    
    using sub = ActionRegistry;
    using type = ENUM;

    template <ENUM i>
    using EntryAt = std::tuple_element_t<static_cast<size_t>(i), std::tuple<Entries...>>;

    /// @brief Runs the Action entry at @p i; see @ref rescope for a Traversal entry.
    template <ENUM i, typename Item, typename... Args>
    static bool dispatch(Item& item, Args&&... args)
    {
        using Entry = EntryAt<i>;
        static_assert(IsAction<Entry>, "dispatch runs an Action; a Traversal entry rescopes instead.");
        return Entry::run(item, static_cast<Args&&>(args)...);
    }

    /**
     * @brief Resolves the Traversal entry at @p i, moving where the walk stands.
     * @return The new item, or nullptr if it could not be resolved (e.g.
     *         "clear ip bgp 10.1.1.1" naming a neighbor that is not configured).
     */
    template <ENUM i, typename Item, typename... Args>
    static auto rescope(Item& item, Args&&... args)
    {
        using Entry = EntryAt<i>;
        static_assert(IsTraversal<Entry>, "rescope resolves a Traversal; an Action entry runs instead.");
        return Entry::resolve(item, static_cast<Args&&>(args)...);
    }
};
}

#endif // ACTION_REGISTRY_HPP
