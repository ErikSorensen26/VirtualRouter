/**
 * @file NeighborConfigs.hpp
 * @brief Session-level configuration accessor for a BGP neighbor with peer-group/session-template inheritance.
 */

#ifndef BGP_NEIGHBOR_CONFIGS_HPP
#define BGP_NEIGHBOR_CONFIGS_HPP

#include <bitset>

#include "registry/config/router/BgpRegistry.h"
#include "bgp/neighbor/PeerTemplate.h"

namespace routing::bgp
{

/**
 * @brief Holds session-level configuration for one BGP neighbor, with optional inheritance
 *        from a PeerGroup or PeerSessionTemplate.
 *
 * Config reads are transparently redirected to the peer-group's session registry for fields
 * listed in the compile-time @ref peerOwnedTable bitmask.  All other fields are read from
 * the per-neighbor session registry.
 *
 * At most one of @c peerGroup or @c peerSession may be set at a time.
 *
 * @ingroup BGP_NEIGHBOR
 */
struct NeighborConfigs
{
    /**
     * @brief Construct with an owned reference to the per-neighbor session config registry.
     * @param cfgs Owning reference to the BgpNeighborSessionRegistry for this neighbor.
     */
    NeighborConfigs(config::BgpNeighborSessionRegistry& cfgs)
        : configs(cfgs)
    {}

    /**
     * @brief Construct for a dynamically created neighbor, inheriting session config from `group`.
     *
     * Unlike the owned-registry constructor above, `configs` here aliases `group`'s
     * own session registry rather than a per-neighbor one — there is no per-neighbor
     * session config to own for a BGP_LISTEN_RANGE-spawned neighbor. `dynamicGroup`
     * records the origin; see @ref Neighbor::getDynamic for how that gates template
     * re-resolution.
     *
     * @param group Peer group this neighbor was spawned from via a BGP_LISTEN_RANGE match.
     */
    NeighborConfigs(PeerGroup& group)
        : dynamicGroup(&group),
          configs(group.getSessionConfigs())
    {}

    /**
     * @brief Read a BgpNeighborSession config field (const overload).
     * @tparam M Config field member pointer.
     * @return Const reference to the config field value.
     */
    template <auto M>
    decltype(auto) get() const
    {
        if (peerGroup && peerOwnedTable.test(config::refl::fieldIndexV<config::BgpNeighborSessionRegistry, M>))
            return peerGroup->getSessionConfigs().template get<M>();
        return configs.template get<M>();
    }

    /**
     * @brief Compile-time bitmask of BgpNeighborSession fields that are inherited from the
     *        peer-group rather than stored per-neighbor.
     *
     * Currently covers LOCAL_AS and its sub-options.
     */
    static constexpr std::size_t sessionFieldCount = config::refl::fieldCount<config::BgpNeighborSessionRegistry>();
    static constexpr std::bitset<sessionFieldCount> peerOwnedTable = [] constexpr {
        std::bitset<sessionFieldCount> b;

        b.set(config::refl::fieldIndexV<config::BgpNeighborSessionRegistry,
              &config::BgpNeighborSessionRegistry::LOCAL_AS>);

        return b;
    }();

    /**
     * @brief Attach this neighbor to a PeerGroup for session-config inheritance.
     *
     * Fails if a PeerSessionTemplate is already set.  Pass @c nullptr to detach.
     *
     * @param group Pointer to the PeerGroup, or nullptr to detach.
     * @return @c true on success; @c false if a session template is already bound.
     */
    bool setPeerGroup(PeerGroup* group)
    {
        if (peerSession)
            return false;
        peerGroup = group;
        configs.setMask(group ? &group->getSessionConfigs() : nullptr);
        return true;
    }

    /**
     * @brief Attach this neighbor to a PeerSessionTemplate for session-config inheritance.
     *
     * Fails if a PeerGroup is already set.  Pass @c nullptr to detach.
     *
     * @param ps Pointer to the PeerSessionTemplate, or nullptr to detach.
     * @return @c true on success; @c false if a peer-group is already bound.
     */
    bool setPeerSessionTemplate(PeerSessionTemplate* ps)
    {
        if (peerGroup)
            return false;
        peerSession = ps;
        configs.setMask(ps ? &ps->getConfigs() : nullptr);
        return true;
    }

    config::BgpNeighborSessionRegistry& getConfigs() { return configs; }
    const config::BgpNeighborSessionRegistry& getConfigs() const { return configs; }
    const PeerGroup* getDynamicGroup() const { return dynamicGroup; }
    const PeerGroup* getPeerGroup() const { return peerGroup; }
    const PeerSessionTemplate* getPeerSessionTemplate() const { return peerSession; }

private:
    PeerGroup* dynamicGroup = nullptr;     ///< Non-owning; listener range created neighbor configs.
    PeerGroup* peerGroup = nullptr;        ///< Non-owning; set when this neighbor belongs to a peer-group.
    PeerSessionTemplate* peerSession = nullptr; ///< Non-owning; set when a session template is applied.
    config::BgpNeighborSessionRegistry& configs; ///< Per-neighbor session config registry (owned reference).
};
} // namespace routing::bgp

#endif // BGP_NEIGHBOR_CONFIGS_HPP

