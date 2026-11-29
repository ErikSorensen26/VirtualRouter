/**
 * @file RoutingTable.h
 * @brief Global per-VRF RIB/FIB facade owning IPv4 and IPv6 Rib instances.
 */

/**
 * @defgroup CORE_ROUTING Core Routing
 * @ingroup CORE
 * @brief Per-VRF RIB/FIB facade, RIB buckets, FIB, and route watcher.
 */

#ifndef ROUTING_TABLE_H
#define ROUTING_TABLE_H

#include <cstdint>
#include <AddressFamily.hpp>
#include <type_traits>

#include "rib/Rib.hpp"

namespace interface { class InterfaceManager; class Interface; }

namespace core
{

/**
 * @brief The global per-VRF Routing Information Base and Forwarding
 *        Information Base facade.
 *
 * `RoutingTable` aggregates an IPv4 `Rib<uint32_t>` and an IPv6
 * `Rib<__uint128_t>` behind a single address-family-dispatching interface.
 * All routing protocols install and withdraw routes here; the data plane reads
 * the FIB via `lookup()`.
 *
 * Template dispatch is resolved at compile time with `if constexpr` so all
 * methods share a single, readable signature while specialising correctly for
 * each address type.
 *
 * ## Architectural Role
 * - Owned by the VRF/`VirtualRouter` and shared (by reference) with every
 *   routing protocol process.
 * - Routes flow in via `addRoute()` / `removeRoute()` (posted asynchronously
 *   to the RIB scheduler).
 * - The data plane calls `lookup()` synchronously under an `RCU::Guard`.
 * - BGP network-command and next-hop tracking use `watchRoute()` /
 *   `watchAddress()` / `unwatchAddress()`.
 *
 * ## Lifecycle & Ownership
 * Constructed with a `ControlScheduler` reference; each Rib creates its own
 * `ProcessQueue` from that scheduler.  The destructor calls `clearAll()` which
 * drains both RIBs, synchronises RCU, and reclaims deferred memory.
 *
 * ## Concurrency Model
 * - `addRoute`, `removeRoute`, `watchRoute`, `watchAddress`, `watchProtocol`,
 *   `unwatchAddress` — thread-safe; they post to the RIB scheduler.
 * - `lookup` — lock-free; caller must hold an `RCU::Guard`.
 * - `clearAll` — blocks until RCU quiesces; do not call from a reader thread.
 *
 * @see Rib
 * @see RouteWatcher
 */
class RoutingTable
{
    Rib<uint32_t>     rib4; ///< IPv4 Routing Information Base.
    Rib<__uint128_t>  rib6; ///< IPv6 Routing Information Base.

public:
    /**
     * @brief Construct a `RoutingTable`, creating one `ProcessQueue` per RIB.
     * @param cs `ControlScheduler` that owns the thread pool.
     */
    RoutingTable(ControlScheduler& cs, interface::InterfaceManager& ifMgr);

    /**
     * @brief Destroy the routing table, clearing all routes and reclaiming RCU memory.
     */
    ~RoutingTable()
    {
        // Does not need to unregister ids, interface manager gets destroyed along with this.
        clearAll();
    }

    /// @brief The best IPv4 route of every prefix, borrowed in place; see Rib::BestRoutes.
    Rib<uint32_t>::BestRoutes bestRoutes4() const { return rib4.bestRoutes(); }

    /// @brief The best IPv6 route of every prefix, borrowed in place; see Rib::BestRoutes.
    Rib<__uint128_t>::BestRoutes bestRoutes6() const { return rib6.bestRoutes(); }

    // ROUTE INSTALLATION

    /**
     * @brief Enqueue installation of a single route.
     *
     * Dispatches to `rib4` or `rib6` based on `AddrType`.  Takes ownership
     * of `entry`.
     *
     * @tparam AddrType `uint32_t` (IPv4) or `__uint128_t` (IPv6).
     * @param entry Heap-allocated route entry to install.
     */
    template <typename AddrType>
    void addRoute(const RibEntry<AddrType>* entry)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            rib4.addRoute(entry);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            rib6.addRoute(entry);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    /**
     * @brief Enqueue installation of a batch of routes.
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param entries Vector of heap-allocated entries; cleared on return.
     */
    template <typename AddrType>
    void addRoutes(std::vector<RibEntry<AddrType>*>& entries)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            rib4.addRoutes(entries);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            rib6.addRoutes(entries);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    // ROUTE WITHDRAWAL

    /**
     * @brief Enqueue withdrawal of a single prefix for a given source.
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param prefix Network prefix address.
     * @param length Prefix length in bits.
     * @param src    Protocol source being removed.
     * @param pid    Process instance ID.
     */
    template <typename AddrType>
    void removeRoute(AddrType prefix, uint8_t length, RouteSource src, uint32_t pid)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            rib4.removeRoute(prefix, length, src, pid);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            rib6.removeRoute(prefix, length, src, pid);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    /**
     * @brief Enqueue withdrawal of a batch of prefixes for a given source.
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param withdraws Vector of (prefix, length) pairs.
     * @param src       Protocol source being removed.
     * @param pid       Process instance ID.
     */
    template <typename PrefixType>
    void removeRoutes(std::vector<PrefixType> withdraws, RouteSource src, uint32_t pid)
    {
        if constexpr (std::is_same_v<PrefixType, types::IPv4Prefix>)
            return rib4.removeRoutes(withdraws, src, pid);
        else if constexpr (std::is_same_v<PrefixType, types::IPv6Prefix>)
            return rib6.removeRoutes(withdraws, src, pid);
        else
            static_assert(always_false<PrefixType>, "Unsupported Prefix Type");
    }

    // LOOKUP

    /**
     * @brief Longest-prefix-match lookup (byte-span form).
     *
     * @warning Caller must hold an `RCU::Guard`; the returned pointer is
     *          valid only within that guard's scope.
     *
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param addr Network-order address span.
     * @return Pointer to the best-matching `RibEntry`, or `nullptr`.
     */
    template <typename AddrType>
    RibEntry<AddrType>* lookup(const types::NetworkSpan<AddrType>& addr, utils::RCU::Guard&)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            return rib4.lookup(addr);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            return rib6.lookup(addr);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    /**
     * @brief Longest-prefix-match lookup (integer address form).
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param addr Destination address.
     * @return Pointer to the best-matching `RibEntry`, or `nullptr`.
     */
    template <typename AddrType>
    RibEntry<AddrType>* lookup(AddrType addr, utils::RCU::Guard& g)
    {
        return lookup<AddrType>(reinterpret_cast<const types::NetworkSpan<AddrType>&>(addr), g);
    }

    /**
     * @brief Exact-match lookup returning every candidate route for a prefix.
     *
     * Forwards to Rib::lookupBucket(). Use this instead of lookup() when the
     * caller needs the losing routes too, such as when showing all protocol
     * candidates for a prefix.
     *
     * @tparam Prefix An IPv4 or IPv6 prefix type.
     * @param prefix The exact prefix to look up.
     * @return The bucket for that prefix, or `nullptr` if no route exists.
     * @warning The guard must outlive the returned pointer and its contents.
     */
    template <types::IsIPPrefix Prefix>
    RibBucket<typename Prefix::Addr>* lookupBucket(const Prefix& prefix, utils::RCU::Guard&)
    {
        using AddrType = typename Prefix::Addr;
        PrefixKey<AddrType> key{prefix.addr, prefix.prefixLength};
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            return rib4.lookupBucket(key);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            return rib6.lookupBucket(key);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    // WATCH SUBSCRIPTIONS

    /**
     * @brief Register a callback for best-route changes on an exact prefix.
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param prefix  Network prefix to watch.
     * @param length  Prefix length in bits.
     * @param ctx     Caller context pointer.
     * @param fn      Callback function.
     * @return Non-zero watch ID on success; 0 on failure.
     */
    template <typename AddrType>
    typename Rib<AddrType>::WatchId watchRoute(AddrType prefix, uint8_t length, void* ctx,
                                               typename Rib<AddrType>::Callback fn)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            return rib4.watchRoute(prefix, length, ctx, fn);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            return rib6.watchRoute(prefix, length, ctx, fn);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
        return 0;
    }

    /**
     * @brief Register a callback tracking the resolving route for a host address.
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param addr Host address to watch.
     * @param ctx  Caller context pointer.
     * @param fn   Callback function.
     * @return Non-zero watch ID, or 0 if unreachable.
     */
    template <typename AddrType>
    typename Rib<AddrType>::WatchId watchAddress(AddrType addr, void* ctx, typename Rib<AddrType>::Callback fn,
                                                 typename Rib<AddrType>::WatchFilter filter = {})
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            return rib4.watchAddress(addr, ctx, fn, filter);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            return rib6.watchAddress(addr, ctx, fn, filter);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
        return 0;
    }

    /**
     * @brief Register a callback for route changes from a specific protocol process.
     * @tparam AddrType `uint32_t` or `__uint128_t`.
     * @param src Protocol source to watch.
     * @param pid Process instance ID.
     * @param ctx Caller context pointer.
     * @param fn  Callback function.
     * @return Non-zero watch ID on success; 0 on failure.
     */
    template <typename AddrType>
    typename Rib<AddrType>::WatchId watchProtocol(RouteSource src, uint64_t pid, void* ctx,
                                  typename Rib<AddrType>::Callback fn)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            return rib4.watchProtocol(src, pid, ctx, fn);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            return rib6.watchProtocol(src, pid, ctx, fn);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
        return 0;
    }

    /**
     * @brief Cancel any watch (prefix, address, or protocol) by ID.
     * @param id Watch ID to cancel.
     * @tparam AddrType `uint32_t` for the IPv4 RIB, `__uint128_t` for IPv6.
     */
    template <typename AddrType>
    void unwatchAddress(uint32_t id)
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            rib4.unwatchRoute(id);
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            rib6.unwatchRoute(id);
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    /**
     * @brief Returns the number of active routes within the selected RIB address family.
     */
    template <typename AddrType>
    size_t size() const
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            return rib4.size();
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            return rib6.size();
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

    /**
     * @brief Remove all routes from both RIBs, synchronise RCU, and reclaim memory.
     *
     * @warning Blocks until RCU quiesces.  Must not be called from a thread
     *          currently holding an `RCU::Guard`.
     */
    void clearAll() noexcept
    {
        rib4.clear();
        rib6.clear();
        utils::RCU::synchronize();
        utils::RCU::tryReclaim();
    }

    template <typename AddrType>
    void wait()
    {
        if constexpr (std::is_same_v<AddrType, uint32_t>)
            rib4.wait();
        else if constexpr (std::is_same_v<AddrType, __uint128_t>)
            rib6.wait();
        else
            static_assert(always_false<AddrType>, "Unsupported Address Type");
    }

private:
    template <typename Prefix>
    void applyConnectedRoute(interface::Interface& iface, Prefix network);
    template <typename Prefix>
    void removeConnectedRoute(Prefix network);

    uint32_t ipv4PrimaryReadyId, ipv4SecondaryReadyId, ipv6ReadyId, ipv6LlReadyId;
    uint32_t ipv4PrimaryDelId, ipv4SecondaryDelId, ipv6DelId, ipv6LlDelId;

    template <typename T> static constexpr bool always_false = false; ///< Helper for static_assert in unsupported-type branches.
};

} // namespace core

#endif // ROUTING_TABLE_H
