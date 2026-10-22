/**
 * @file InterfaceManager.h
 * @brief Per-VRF interface store and lifecycle/IP event bus.
 * @ingroup INTERFACE
 */

// InterfaceManager.h

// TODO: fix race condition

#ifndef INTERFACE_MANAGER_H
#define INTERFACE_MANAGER_H

#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <EventManager.hpp>
#include "interface/configs/InterfaceType.hpp"

namespace types { struct IPPrefix; }

namespace interface
{

class Interface;

enum class InterfaceType : uint8_t; ///< Forward declaration; see interface/configs/InterfaceType.hpp.

/**
 * @class InterfaceManager
 * @brief Centralised store and event bus for all interfaces in a VRF.
 *
 * Owns the per-VRF interface map and exposes a callback system so that
 * protocols (EIGRP, OSPF, BGP, …) can register once and be notified
 * whenever *any* interface — present or future — transitions UP or DOWN.
 *
 * ## Callback guarantees
 * - A callback registered with `on()` fires for every interface that
 *   subsequently changes to that state, including interfaces added after
 *   the registration.
 * - Callbacks are invoked outside of any InterfaceManager lock; it is
 *   safe for a callback to call `on()` / `off()` / `get()` / `snapshot()`.
 * - The order in which callbacks fire for a single event is unspecified.
 *
 * ## Thread safety
 * - `mutex` guards `interfaces`; every access takes an exclusive lock, including reads.
 * - `notify()` copies the relevant callbacks (via the owning `EventManager`) before
 *   invoking them, so no lock is held while protocol code runs.
 */
class InterfaceManager
{
public:
    using StateEventMgr = utils::EventManager<StateChange, Interface>;
    using IPEventMgr = utils::EventManager<IPEvent, Interface, const types::IPPrefix>;

    /**
     * @brief Add an interface to the VRF.
     * @return The inserted pointer, or nullptr if the key is already present.
     */
    Interface* add(Interface* iface, InterfaceKey key);

    /**
     * @brief Look up an interface by key.
     * @return Pointer or nullptr if not found.
     */
    Interface* get(InterfaceKey key) const;

    /**
     * @brief Remove an interface from the VRF.
     *
     * Fires a DOWN event *after* the interface has been removed from the map
     * so that callbacks cannot observe it via `get()`.
     *
     * @return true if found and removed, false otherwise.
     */
    bool remove(InterfaceKey key);

    /// @brief True if this VRF currently has no interfaces.
    bool empty() const noexcept;

    /**
     * @brief Return a copy of the current interface map for safe iteration.
     */
    std::unordered_map<InterfaceKey, Interface*> snapshot() const;

    /**
     * @brief Subscribes to an administrative interface state change (@ref interface::StateChange::IF_READY / IF_DOWN).
     *
     * @param event  The event to subscribe to.
     * @param ctx    Pointer to context object used in callback.
     * @param cb     Callback invoked with the affected interface and event.
     * @return       An opaque ID that can be passed to `unsubscribe()` to unsubscribe.
     */
    StateEventMgr::Id subscribe(StateChange event, void* ctx, StateEventMgr::Callback cb);

    /**
     * @brief Subscribes to an IPv4/IPv6 address lifecycle event (@ref interface::IPEvent).
     *
     * Covers primary/secondary add and delete for IPv4, link-local and routable add/delete
     * for IPv6, and the conflict (duplicate address) variant of each.
     *
     * @param event  The event to subscribe to.
     * @param ctx    Pointer to context object used in callback.
     * @param cb     Callback invoked with the affected interface, prefix, and event.
     * @return       An opaque ID that can be passed to `unsubscribe()` to unsubscribe.
     */
    IPEventMgr::Id subscribe(IPEvent event, void* ctx, IPEventMgr::Callback cb);

    /**
     * @brief Unsubscribe a previously registered callback.
     *
     * No-op if `id` is not currently registered.
     */
    void unsubscribe(StateEventMgr::Id id);

    /**
     * @brief Unsubscribe a previously registered callback.
     *
     * No-op if `id` is not currently registered.
     */
    void unsubscribe(IPEventMgr::Id id);

    /**
     * @brief Deliver an event to all matching subscribers.
     *
     * Called by Interface when its state changes. Safe to call from any thread.
     */
    void notify(StateChange event, Interface& iface);

    /**
     * @brief Deliver an event to all matching subscribers.
     *
     * Called by Interface when its state changes. Safe to call from any thread.
     */
    void notify(IPEvent event, Interface& iface, const types::IPPrefix& addr);

private:
    friend class Interface;

    mutable std::mutex mutex; ///< Guards `interfaces`.
    std::unordered_map<interface::InterfaceKey, Interface*> interfaces; ///< All interfaces in this VRF.

    StateEventMgr stateEventMgr;
    IPEventMgr ipEventMgr;
};

} // namespace interface

#endif // INTERFACE_MANAGER_H
