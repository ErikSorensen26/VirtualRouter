/**
 * @file NeighborAfConfigs.hpp
 * @brief Per-neighbor, per-address-family configuration accessor with peer-group/policy-template inheritance.
 */

#ifndef BGP_NEIGHBOR_AF_CONFIGS_HPP
#define BGP_NEIGHBOR_AF_CONFIGS_HPP

#include <bitset>

#include "registry/config/router/BgpRegistry.h"
#include "bgp/neighbor/PeerTemplate.h"

namespace routing::bgp
{

/**
 * @brief Holds AF-level configuration for one neighbor + one AFI/SAFI, with optional
 *        inheritance from a PeerGroup or PeerPolicyTemplate.
 *
 * Config reads are transparently redirected to the peer-group or policy-template registry
 * for fields that are owned at the group/template level (tracked by the compile-time
 * bitsets @ref peerOwnedTable and @ref peerOwnedBaseTable).  All other fields are read
 * from the per-neighbor registry.
 *
 * At most one of @c peerGroup or @c peerPolicy may be set at a time.
 *
 * @ingroup BGP_NEIGHBOR
 */
struct NeighborAfConfigs
{
    /**
     * @brief Construct with a specific AFI/SAFI and an owned config registry reference.
     * @param fam  The address family this object covers.
     * @param cfgs Owning reference to the per-neighbor AF config registry.
     */
    NeighborAfConfigs(const AfiSafi& fam, config::BgpNeighborRegistry& cfgs)
        : family(fam), configs(cfgs)
    {}

    /**
     * @brief Read a BgpAfBase config field, falling back to the peer-group when applicable.
     * @tparam M Config field member pointer.
     * @return Reference to the config field value.
     */
    template <auto M> requires config::IsFieldOf<M, config::BgpAfBaseRegistry>
    decltype(auto) get() const
    {
        if (peerGroup && peerOwnedBaseTable.test(config::refl::fieldIndexV<config::BgpAfBaseRegistry, M>))
            return peerConfigs->template get<&config::BgpNeighborRegistry::AF_BASE>().get().template get<M>();
        return configs.template get<&config::BgpNeighborRegistry::AF_BASE>().get().template get<M>();
    }

    /**
     * @brief Read a BgpNeighbor config field (const overload).
     * @tparam M Config field member pointer.
     * @return Const reference to the config field value.
     */
    template <auto M> requires config::IsFieldOf<M, config::BgpNeighborRegistry>
    decltype(auto) get() const
    {
        if (peerGroup && peerOwnedTable.test(config::refl::fieldIndexV<config::BgpNeighborRegistry, M>))
            return peerConfigs->template get<M>();
        return configs.template get<M>();
    }

    /**
     * @brief Compile-time bitmask of BgpAfBase fields that are inherited from the peer-group
     *        rather than stored per-neighbor.
     */
    static constexpr std::bitset<config::refl::fieldCount<config::BgpAfBaseRegistry>()> peerOwnedBaseTable = [] constexpr {
        std::bitset<config::refl::fieldCount<config::BgpAfBaseRegistry>()> b;

        b.set(config::refl::fieldIndexV<config::BgpAfBaseRegistry, &config::BgpAfBaseRegistry::ADDITIONAL_PATHS_RECEIVE>);
        b.set(config::refl::fieldIndexV<config::BgpAfBaseRegistry, &config::BgpAfBaseRegistry::ADDITIONAL_PATHS_SEND>);
        b.set(config::refl::fieldIndexV<config::BgpAfBaseRegistry, &config::BgpAfBaseRegistry::ADDITIONAL_PATHS_SELECT_ALL>);
        b.set(config::refl::fieldIndexV<config::BgpAfBaseRegistry, &config::BgpAfBaseRegistry::ADDITIONAL_PATHS_SELECT_BEST>);
        b.set(config::refl::fieldIndexV<config::BgpAfBaseRegistry, &config::BgpAfBaseRegistry::ADDITIONAL_PATHS_SELECT_GROUP_BEST>);
        b.set(config::refl::fieldIndexV<config::BgpAfBaseRegistry, &config::BgpAfBaseRegistry::ADDITIONAL_PATHS_SELECT_BEST_EXTERNAL>);

        return b;
    }();

    /**
     * @brief Compile-time bitmask of BgpNeighbor fields that are inherited from the peer-group
     *        rather than stored per-neighbor.
     */
    static constexpr std::bitset<config::refl::fieldCount<config::BgpNeighborRegistry>()> peerOwnedTable = [] constexpr {
        std::bitset<config::refl::fieldCount<config::BgpNeighborRegistry>()> b;

        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ADVERTISE_DIVERSE_PATH_BACKUP>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ADVERTISE_DIVERSE_PATH_MPATH>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ADVERTISE_MAP>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ADVERTISE_MAP_EXIST_CONDITION>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ADVERTISE_MAP_NON_EXIST_CONDITION>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ANNOUNCE_RPKI_STATE>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ORF_BOTH>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ORF_RECEIVE>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::DISTRIBUTE_LIST_OUT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::DISTRIBUTE_LIST_OUT_INTERFACE>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::FILTER_LIST_OUT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::NEXT_HOP_SELF>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::NEXT_HOP_SELF_ALL>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::NEXT_HOP_UNCHANGED>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::PREFIX_LIST_OUT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::REMOVE_PRIVATE_AS>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ROUTE_MAP_OUT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ROUTE_REFLECTOR_CLIENT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ROUTE_SERVER_CLIENT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::ROUTE_SERVER_CLIENT_CONTEXT>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::SEND_COMMUNITY>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::SEND_COMMUNITY_BOTH>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::SEND_COMMUNITY_EXTENDED>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::SEND_COMMUNITY_STANDARD>);
        b.set(config::refl::fieldIndexV<config::BgpNeighborRegistry, &config::BgpNeighborRegistry::UNSUPPRESS_MAP>);

        return b;
    }();

    /**
     * @brief Attach this neighbor AF to a PeerGroup for config inheritance.
     *
     * Fails if a PeerPolicyTemplate is already set.  Passing @c nullptr detaches
     * any existing peer-group association.
     *
     * @param group Pointer to the PeerGroup, or nullptr to detach.
     * @return @c true on success; @c false if a policy template is already bound.
     */
    bool setPeerGroup(PeerGroup* group)
    {
        if (peerPolicy)
            return false;
        peerGroup = group;
        peerConfigs = group ? group->getAfConfigs(family) : nullptr;
        if (peerGroup) assert(peerConfigs);
        configs.setMask(group ? group->getAfConfigs(family) : nullptr);
        return true;
    }

    /**
     * @brief Attach this neighbor AF to a PeerPolicyTemplate for config inheritance.
     *
     * Fails if a PeerGroup is already set.  Passing @c nullptr detaches any existing
     * policy-template association.
     *
     * @param pp Pointer to the PeerPolicyTemplate, or nullptr to detach.
     * @return @c true on success; @c false if a peer-group is already bound.
     */
    bool setPeerPolicyTemplate(PeerPolicyTemplate* pp)
    {
        if (peerGroup)
            return false;
        peerPolicy = pp;
        configs.setMask(peerPolicy ? &pp->getConfigs() : nullptr);
        return true;
    }

    config::BgpNeighborRegistry& getConfigs() { return configs; }
    const config::BgpNeighborRegistry& getConfigs() const { return configs; }
    PeerGroup* getPeerGroup() { return peerGroup; }
    const PeerGroup* getPeerGroup() const { return peerGroup; }
    PeerPolicyTemplate* getPeerPolicyTemplate() { return peerPolicy; }
    const PeerPolicyTemplate* getPeerPolicyTemplate() const { return peerPolicy; }

private:
    AfiSafi family; ///< The address family this object covers.

    PeerGroup* peerGroup = nullptr;            ///< Non-owning; set when this neighbor belongs to a peer-group.
    config::BgpNeighborRegistry* peerConfigs = nullptr; ///< AF-level config from the peer-group (non-owning).

    PeerPolicyTemplate* peerPolicy = nullptr;  ///< Non-owning; set when a policy template is applied.
    config::BgpNeighborRegistry& configs; ///< Per-neighbor AF config registry (owned reference).
};
} // namespace routing::bgp

#endif // BGP_NEIGHBOR_AF_CONFIGS_HPP

