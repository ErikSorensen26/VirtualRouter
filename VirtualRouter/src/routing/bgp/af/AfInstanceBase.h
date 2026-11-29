/**
 * @file AfInstanceBase.h
 * @brief Non-template interface to an @ref AddressFamilyInstance.
 */

#ifndef BGP_AF_INSTANCE_BASE_H
#define BGP_AF_INSTANCE_BASE_H

#include <cstdint>

#include "bgp/af/DirtyState.hpp"

namespace routing::bgp
{
class Session;
struct IncomingUpdate;
struct Notification;

/**
 * @brief Non-template handle for an @ref AddressFamilyInstance.
 * @ingroup BGP_AF
 *
 * Two callers cannot name the template: the config registry fires plain
 * `void(*)(void*)` applier callbacks (see BgpRegistry.cpp) that carry the owning
 * object as a `void*`, and everything that drives a family at runtime (BgpScope,
 * NeighborAf, BgpRx, BgpProcess) only wants to call it. Both go through this base
 * so those translation units never see `AddressFamilyInstance<N>`, whose complete
 * type drags in four RIB tables, the decision engine and the egress policy. The
 * instance registers itself as its config context as an `AfInstanceBase*`, so the
 * pointer a callback receives is always upcastable here.
 *
 * The mark* entry points only record a dirty category and arm the debounce timer;
 * the actual recompute happens later in @ref AddressFamilyInstance::flushDirty.
 */
struct AfInstanceBase
{
    virtual ~AfInstanceBase() = default;

    /// Mark an inbound-pipeline category dirty for @p peerRid (0 = all peers).
    virtual void markInboundDirty(InDirty category, uint32_t peerRid = 0) = 0;
    /// Record that @p peerRid's NeighborAf has dirty outbound attributes, and arm the flush.
    virtual void markNeighborOutDirty(uint32_t peerRid) = 0;
    /// Mark a process-AF (Loc-RIB / decision) category dirty.
    virtual void markAfDirty(AfDirty category) = 0;

    /// Post @ref markAfDirty onto the BGP scheduler.
    virtual void enqueueMarkAfDirty(AfDirty category) = 0;

    /// Reconcile network-statement RIB watches after the NETWORK list changed.
    virtual void enqueueSyncNetwork() = 0;

    /// Apply an inbound UPDATE from @p session; false if @p error was set.
    virtual bool onUpdateFromPeer(Session& session, IncomingUpdate& uinfo, Notification& error) = 0;
    /// Send the initial UPDATE dump to a newly established peer.
    virtual void onPeerEstablished(Session& session) = 0;
    /// Re-send the Loc-RIB to the peer (ROUTE-REFRESH).
    virtual void refreshPeer(Session& session) = 0;
    /// Peer requested a graceful restart: park this family's routes from it.
    virtual void onPeerBorr(Session& session) = 0;
    /// Peer finished restarting: purge the stale routes parked by @ref onPeerBorr.
    virtual void onPeerEorr(Session& session) = 0;
    /// Periodic scan: retry deferred work and advance timers.
    virtual void scan() = 0;
    /// Withdraw everything learned from @p peer (its session went down).
    virtual void invalidatePeer(uint32_t peer) = 0;
    /// Advertise the configured default route to @p session.
    virtual void sendDefaultOriginate(Session& session) = 0;
    /// Withdraw the default route previously advertised to @p session.
    virtual void withdrawDefaultOriginate(Session& session) = 0;
};
} // namespace routing::bgp

#endif // BGP_AF_INSTANCE_BASE_H
