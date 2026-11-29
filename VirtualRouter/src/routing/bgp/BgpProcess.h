/**
 * @file BgpProcess.h
 * @brief Top-level BGP process: one per configured AS, owns a BgpScope per VRF.
 * @ingroup BGP
 */

#ifndef BGP_PROCESS_H
#define BGP_PROCESS_H

#include <memory>

#include "registry/show/data/Statistic.hpp"
#include "registry/show/stats/bgp/BgpShow.h"
#include "BgpTypes.hpp"
#include "af/DirtyState.hpp"
#include "attributes/AttributeManager.hpp"
#include "neighbor/PeerTemplate.h"

namespace core { class Global; }
namespace config { struct BgpRegistry; struct BgpNeighborSessionRegistry; struct BgpNeighborRegistry; struct BgpAddressFamilyRegistry; }

class Internal_BgpTest;
class BenchmarkBgpTest;

namespace show::bgp { struct Bgp; }

namespace routing::bgp
{
class BgpScope;

/**
 * @brief Top-level object for one configured AS; owns one BgpScope per VRF it runs in.
 * @ingroup BGP
 *
 * A single BGP process can run in multiple VRFs simultaneously (each `network`,
 * neighbor, or address-family config can target a different VRF). BgpProcess is
 * the router-wide anchor for that AS; @ref BgpScope is the actual per-VRF runtime
 * state (neighbors, sessions, RIBs).
 *
 * ## Architectural Role
 * The BGP config registry (@ref config::BgpRegistry) applies against this object,
 * not against individual scopes — registry appliers cast their config-apply
 * context to `BgpProcess*` (see `BgpRegistry.cpp`'s "Process-level" appliers).
 * The per-scope `enqueue*` methods fan that single
 * config-apply event out to every affected `BgpScope`.
 *
 * ## Lifecycle & Ownership
 * `scopes` is keyed by VRF name and populated lazily: @ref enqueueAddressFamily
 * creates a `BgpScope` the first time an AF is enabled for a given VRF. On a disable it posts
 * the work, then erases the scope only if its AF map is already empty, without waiting for that task. Peer groups, session templates, and
 * policy templates (`peerTemplates`) are process-wide — shared across every VRF
 * this AS runs in, not duplicated per scope.
 *
 * ## Concurrency Model
 * BgpProcess itself has no scheduler of its own. The `enqueue*` methods that change a `BgpScope` post onto that scope's scheduler,
 * so that mutation happens on the scope's own thread; the peer-group and template syncs change `peerTemplates` directly on the caller's thread. `scopes` and
 * `peerTemplates` are read here directly (not posted), so `enqueue*` calls and
 * anything that creates/destroys a scope must run on the same thread — normally
 * the CLI/config-apply thread.
 *
 * @see BgpScope
 */
class BgpProcess
{
    friend struct ::show::bgp::Bgp; // reads scopes for `show bgp`
public:
    /**
     * @brief Constructs the process for the given AS.
     *
     * Resolves the router ID from `reg`'s BGP_ROUTER_ID if set, otherwise
     * calculates it from the default VRF.
     *
     * @param reg    Process-level BGP configuration registry.
     * @param as     Local AS number.
     * @param global Owning system controller; used to resolve VRFs by name.
     */
    BgpProcess(const config::BgpRegistry& reg, uint32_t as, core::Global& global);

    /**
     * @brief Destructs the process, tearing down every owned BgpScope.
     *
     * Resets the config context, then clears `scopes`. Each BgpScope destructor waits for its queue,
     * releases it, then destroys its sessions, neighbor table and address families.
     */
    ~BgpProcess();

    uint32_t getRouterId() const;

    void enqueueNeighbor(config::BgpNeighborSessionRegistry* cfgs, const types::IPAddress& addr);
    void enqueueSyncPeerGroup(config::BgpNeighborSessionRegistry* cfgs, const std::string& group);
    void enqueueSyncPeerSessionTemplate(config::BgpNeighborSessionRegistry* cfgs, const std::string& sess);
    void enqueueSyncPeerPolicyTemplate(config::BgpNeighborRegistry* cfgs, const std::string& policy);
    void enqueueAddressFamily(const AfiSafi& afiSafi, config::BgpAddressFamilyRegistry* cfgs, const std::string& vrf);
    void enqueueMarkAllAfDirty(AfDirty category);
    void enqueueMarkAllInbound(InDirty category);
    void enqueueMarkAllOutbound(OutAttr attr);
    void enqueueRestartAllSessions();
    void enqueueSyncConfederation();

    core::Global& global; ///< Owning system controller; set at construction. Used to resolve VRFs by name.

    const uint32_t asNumber; ///< Local AS number — immutable after construction.

    [[= ::show::Statistic{}]] ::show::bgp::Bgp stat; ///< What `show bgp` reads; built with the object, ahead of the scopes that publish into it.

private:
    friend class BgpScope;
    friend class PeerTemplateTable;
    friend class ::Internal_BgpTest;
    friend class ::BenchmarkBgpTest;
    friend class BgpRx; // resolves findAddressFamily() while dispatching inbound UPDATEs

    AttributeManager attrMgr;     ///< Flyweight store for path attributes shared across all sessions.
    PeerTemplateTable peerTemplates; ///< Peer groups and session/policy templates for this process.

    const config::BgpRegistry& configs;         ///< Process-level BGP configuration.

    std::unordered_map<std::string, BgpScope> scopes;

    uint32_t rid;
};
} // namespace routing::bgp

#endif // BGP_PROCESS_H
