/**
 * @file BgpScope.h
 * @brief Per-VRF BGP scope object — owns one AS number / VRF pair's worth of
 *        BGP runtime state.
 */

/**
 * @defgroup BGP BGP
 * @ingroup ROUTING
 * @brief Full RFC 4271 BGP implementation with MP-BGP, AS4, and route reflection.
 */

#ifndef BGP_SCOPE_H
#define BGP_SCOPE_H

#include <memory>
#include <unordered_map>

#include <IPAddress.h>

#include "ControlScheduler.h"
#include "bgp/BgpTypes.hpp"
#include "bgp/af/AfInstanceBase.h"
#include "bgp/neighbor/NeighborTable.h"
#include "transport/tcp/Listener.h"

namespace core { class VirtualRouter; }
namespace config { struct BgpTransportBaseRegistry; struct BgpRegistry; struct BgpAddressFamilyRegistry; }

class Internal_BgpTest;

namespace show::bgp { struct Bgp; }

/**
 * @namespace routing::bgp
 * @brief BGP routing protocol implementation.
 *
 * Contains the full RFC 4271 BGP-4 stack including session management, the
 * RFC 4271 finite-state machine, MP-BGP address-family instances, the RIB
 * decision process, and attribute flyweight management.  All FSM work is
 * serialised through the @ref BgpScope scheduler (ProcessQueue).
 */
namespace routing::bgp
{
class BgpProcess;
class BgpNeighbor;
class Session;
class BgpRx;
class BgpTx;
class AttributeManager;

/**
 * @brief BGP scope object for one AS number / VRF pair.
 * @ingroup BGP
 *
 * BgpScope owns every runtime object for a single AS number / VRF pair's
 * worth of BGP state. It contains:
 * - A @ref NeighborTable of all configured and dynamic neighbors.
 * - One @ref AddressFamilyInstance per enabled AFI/SAFI, stored in
 *   `addressFamilies` behind an @ref AfInstanceBase pointer.
 * - One @ref Session per established or connecting peer (keyed by peer address).
 * - A shared @ref AttributeManager (flyweight path-attribute store).
 * - A `ProcessQueue` (`scheduler`) that serialises all FSM and RIB work.
 * - A TCP `Listener` that accepts inbound BGP connections on port 179.
 *
 * ## Architectural Role
 * BgpScope sits between the CLI/config layer (which configures neighbors and
 * address families) and the per-session FSM layer.  It does not implement the
 * RFC 4271 FSM directly; that lives in @ref Fsm, owned by each @ref Session.
 * BgpScope provides the scheduling context that all FSM callbacks post work
 * into, ensuring that no two sessions mutate shared state concurrently.
 *
 * ## Lifecycle & Ownership
 * Constructed by the routing infrastructure with an AS number and a pointer to
 * the owning VRF (@ref core::VirtualRouter).  The destructor closes the TCP
 * listener and cancels all scheduler timers before freeing sessions and
 * address-family instances.
 *
 * ## Concurrency Model
 * The `scheduler` ProcessQueue is the single serialisation point.  TCP stack
 * callbacks (`onConnectCallback`, `onAcceptCallback`, `onReceiveCallback`) are
 * static and post events into the scheduler — they never touch FSM state
 * directly.  All methods that modify sessions, the neighbor table, or RIBs
 * must run on the scheduler thread.
 *
 * @warning Calling any non-const method from outside the scheduler thread
 * without explicit synchronisation causes a data race and undefined behaviour.
 *
 * @see Session
 * @see AddressFamilyInstance
 * @see NeighborTable
 */
class BgpScope
{
public:
    /**
     * @brief Constructs a BGP scope for the given AS and VRF.
     *
     * Initializes the TCP listener on port 179, creates the scheduler queue,
     * and registers the three static TCP callbacks.  No sessions or address
     * families are started at construction time; those are driven by config
     * sync via @ref NeighborTable::syncNeighbors() and @ref enableAddressFamily().
     *
     * @param proc Owning BgpProcess for this scope's AS; must outlive this object.
     * @param vrf  Owning VRF; must outlive this object.
     */
    BgpScope(BgpProcess& proc, core::VirtualRouter& vrf);

    /// @brief The process stat this scope's peers publish their rows into.
    ::show::bgp::Bgp& processStat() const;

    /**
     * @brief Destroys the BGP scope.
     *
     * Performs an ordered teardown:
     * - Stops the TCP listener (no new inbound connections accepted).
     * - Cancels all pending scheduler timers.
     * - Sends NOTIFICATION (Cease) on every established session.
     * - Destroys all Session objects, then AddressFamilyInstance objects,
     *   then the NeighborTable (order matters: sessions hold references into
     *   the neighbor table).
     */
    ~BgpScope();

    BgpScope(const BgpScope&) = delete;
    BgpScope& operator=(const BgpScope&) = delete;

    core::VirtualRouter& routingInstance; ///< Owning VRF; set at construction.

    // SESSIONS

    /**
     * @brief Looks up an active session by peer IP address.
     *
     * @return Pointer to the session, or `nullptr` if no session exists for
     *         the given address.
     */
    Session* findSession(const types::IPAddress& addr);

    /**
     * @brief Initiates an outbound (active) TCP connection to the neighbor.
     *
     * Creates a @ref Session if one does not already exist, then starts the
     * FSM with a `MANUAL_START` event.  If the neighbor's SHUTDOWN config flag
     * is set the call is a no-op.
     *
     * @warning Must be called from the scheduler thread.
     */
    void startActiveSession(Neighbor& nbr);

    /**
     * @brief Prepares a neighbor to accept an inbound (passive) connection.
     *
     * Creates a @ref Session configured for passive mode and posts
     * `MANUAL_START_PASSIVE_TCP` to the FSM.
     *
     * @warning Must be called from the scheduler thread.
     */
    void startPassiveSession(Neighbor& nbr);

    /**
     * @brief Called by @ref Session when the FSM transitions to ESTABLISHED.
     *
     * Registers the peer's Router ID in the neighbor table and notifies every
     * enabled @ref AddressFamilyInstance to begin sending initial UPDATEs to
     * the new peer.
     */
    void onSessionEstablished(Session& session);

    /**
     * @brief Called by @ref Session when the FSM leaves the ESTABLISHED state.
     *
     * Withdraws all routes learned from the peer, clears the RID-to-neighbor
     * mapping, and sets `Neighbor::session = nullptr`.
     */
    void onSessionDown(Session& session);

    // NEIGHBORS

    /**
     * @brief Administratively shuts down the neighbor session.
     *
     * Sends a NOTIFICATION (Cease / Administrative Shutdown) and transitions
     * the FSM to Idle.  The session object is retained so that it can be
     * restarted via @ref unshutdownNeighbor without reconfiguration.
     */
    void shutdownNeighbor(Neighbor& nbr);

    /**
     * @brief Lifts an administrative shutdown and restarts the session.
     *
     * Clears the shutdown flag and restarts the session via
     * @ref startActiveSession or @ref startPassiveSession depending on whether
     * the neighbor is configured as active or passive.
     */
    void unshutdownNeighbor(Neighbor& nbr);

    // ADDRESS FAMILIES

    /**
     * @brief Looks up an address-family instance by AFI/SAFI at runtime.
     *
     * @return Pointer to the instance, or `nullptr` if the AF has not been
     *         enabled. The concrete `AddressFamilyInstance<N>` is only
     *         constructible from BgpScope.cpp, which keeps the templates out of
     *         every other translation unit.
     */
    AfInstanceBase* findAddressFamily(const AfiSafi& afi);

    /**
     * @brief Invokes `fn(afi)` for every enabled address family.
     *
     * @tparam F Callable with signature `void(const AfiSafi&)`.
     */
    template <typename F>
    void forEachAf(F&& fn) const;

    /**
     * @brief Removes and destroys an address-family instance.
     *
     * Withdraws all Loc-RIB routes for the AF from the global RIB before
     * destroying the instance.
     */
    void disableAddressFamily(const AfiSafi& af);

    /**
     * @brief Enables an address-family instance, creating it if needed.
     *
     * Idempotent: a no-op if `af` is already enabled. The new instance
     * subscribes to the appropriate network-command RIB watches inside its
     * constructor.
     *
     * @param af    AFI/SAFI to enable.
     * @param cfgs  Address-family configuration registry for the new instance.
     */
    void enableAddressFamily(const AfiSafi& af, config::BgpAddressFamilyRegistry& cfgs);

    /**
     * @name TCP Callbacks
     * Static callbacks registered with the TCP stack.  They enqueue work onto
     * the scheduler and must never touch FSM state directly.
     */
    ///@{
    static void onConnectCallback(void* scopePointer, transport::tcp::ConnCallbackCtx& ctx) noexcept;
    static void onAcceptCallback(void* scopePointer, transport::tcp::AcceptCallbackCtx& ctx) noexcept;
    static void onReceiveCallback(void* scopePointer, transport::tcp::RecvCallbackCtx& ctx) noexcept;
    ///@}

    /** @brief Returns the owning BgpProcess's configuration registry. */
    const config::BgpRegistry& configs() const;

    /** @brief Returns the AttributeManager shared across all sessions of the owning BgpProcess. */
    AttributeManager& getAttrMgr();

private:
    friend class BgpProcess;
    friend struct ::show::bgp::Bgp; // walks ntable for `show bgp neighbors`
    friend class NeighborTable;
    friend class PeerTemplateTable;
    friend class ScopeAccessor;

    /// Schedules the next BGP scan-time timer (BGP_SCAN_TIME config).
    void scheduleScan();

    transport::tcp::Listener listener; ///< Passive TCP listener on port 179.

    core::ProcessQueue scheduler; ///< Single-threaded event queue; all BGP FSM work runs here.
    NeighborTable ntable;         ///< Configured and dynamic neighbor registry.

    std::unordered_map<AfiSafi, AfInstanceBase*> addressFamilies; ///< Enabled AFI/SAFI instances, owned by the scope.

    std::unordered_map<types::IPAddress, Session> sessions;              ///< Live sessions, keyed by peer IP.

    BgpProcess& process; ///< Top-level BGP process.
};

template <typename Fn>
void BgpScope::forEachAf(Fn&& fn) const
{
    for (const auto& [afi, afv] : addressFamilies)
        fn(afi);
}

} // namespace routing::bgp

#endif // BGP_SCOPE_H
