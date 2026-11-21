/**
 * @file Arp.h
 * @brief IPv4 ARP cache and address-resolution engine.
 */

#ifndef ARP_H
#define ARP_H

#include <chrono>
#include <vector>
#include <unordered_map>
#include <lockfree/UnorderedMap.hpp>
#include <queue>
#include <IPAddress.h>
#include <Mac.h>
#include <ControlScheduler.h>
#include <string>
#include "interface/configs/InterfaceType.hpp"

namespace core { class Global; }
namespace interface { class Interface; }
namespace config { struct ArpRegistry; }
namespace processing { class PacketBuilder; }
namespace packet { struct ArpHeader; }

class Internal_ArpTest;

namespace infrastructure
{

/**
 * @class Arp
 * @brief IPv4 ARP cache and resolution engine for a single network interface.
 *
 * Manages the ARP cache for one interface: sends ARP requests, processes
 * incoming replies, handles proxy-ARP entries, and queues packets that are
 * waiting for a next-hop MAC to be resolved.
 *
 * The data-plane table (`arpTable`) is a lock-free map readable from any thread
 * and written only on the scheduler. The control-plane cache (`arpCache`) is a lock-free map of
 * @ref ArpCacheEntry objects: only the interface control scheduler writes it,
 * and a show reads an entry's public getters in place from any thread under an
 * RCU guard, since a dropped entry is retired through RCU.
 *
 * @ingroup INFRASTRUCTURE
 */
class Arp
{
public:
    friend class ::Internal_ArpTest;
    friend class interface::Interface; ///< Needs clear() for teardown ordering.

    /**
     * @enum ArpCacheStatus
     * @brief Resolution state of an ARP cache entry.
     */
    enum class ArpCacheStatus
    {
        INCOMPLETE, ///< Request sent, no reply yet; queued packets wait on this entry.
        COMPLETE,   ///< MAC resolved; entry is live in the data-plane table and subject to renewal.
    };

    /**
     * @class ArpCacheEntry
     * @brief Control-plane ARP cache entry, written in place by the scheduler, plus the scheduler's own resolution state.
     *
     * The entry holds data, not a show: `show arp` builds a row that reads it (see show::arp::Entry) rather than the
     * entry spelling the format's props itself. Its getters are safe from any thread while the reader holds an RCU
     * guard, since a dropped entry is retired through RCU; everything else is private to the scheduler that owns it.
     */
    class ArpCacheEntry
    {
    public:
        // Defined in Arp.cpp: the packet queue member needs processing::PacketBuilder complete.
        ArpCacheEntry(types::IPv4Address address, interface::InterfaceKey iface);
        ~ArpCacheEntry();

        types::IPv4Address address() const noexcept { return ip; }
        types::Mac mac() const noexcept { return macAddress.load(std::memory_order_relaxed); }
        interface::InterfaceKey interface() const noexcept { return ifKey; }
        ArpCacheStatus state() const noexcept { return status.load(std::memory_order_relaxed); }

        /// @brief When a reply last resolved the entry, in steady-clock time; the epoch when none has, as for a static entry.
        std::chrono::steady_clock::time_point learnedAt() const noexcept
        {
            return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(learned.load(std::memory_order_relaxed)));
        }

    private:
        friend class Arp;
        friend class ::Internal_ArpTest;

        const types::IPv4Address ip;
        const interface::InterfaceKey ifKey; ///< The interface whose cache holds the entry.
        std::atomic<ArpCacheStatus> status{ArpCacheStatus::INCOMPLETE}; ///< Current resolution state.
        std::atomic<types::Mac> macAddress{};                           ///< MAC address associated with the IP.
        std::atomic<int64_t> learned{0};                                ///< steady_clock ticks when a reply resolved it; 0 for static or unresolved.

        // Scheduler only.
        std::queue<processing::PacketBuilder> queue;         ///< Packets queued while waiting on resolution.
        uint32_t expireTimerId = 0;                          ///< Timer id for the lifespan of the arp entry.
        uint32_t requestTimerId = 0;                         ///< Timer id for arp requests.
        uint32_t retries = 0;                                ///< Request or renewal-probe attempts sent so far.
        std::chrono::steady_clock::time_point expiryTime;    ///< Expiration time for this cache entry.
        std::chrono::steady_clock::time_point renewalTime;   ///< Renewal time for this cache entry.
    };

    /// @brief The cache, keyed by address in host order.
    using Cache = types::lockfree::UnorderedMap<uint32_t, ArpCacheEntry*>;

    /**
     * @brief The cache as a show reads it, in place, from any thread.
     * @warning A loop over it holds its own RCU guard; hold a `utils::RCU::Guard` to use an entry after the loop ends,
     *          since a dropped entry is retired through RCU.
     */
    const Cache& cache() const noexcept { return arpCache; }

    /**
     * @brief Constructs the ARP instance for one interface.
     * @param interface Interface this ARP instance resolves on; must outlive it.
     */
    explicit Arp(interface::Interface& interface);

    /// @brief Releases the control-plane scheduler and clears the ARP cache and data-plane table.
    ~Arp();

    /**
     * @brief Loads static ARP entries from VRF config and marks the instance as running.
     *
     * Must be called on the control scheduler.
     */
    void initiateArp();

    /**
     * @brief Clears the ARP cache and re-initialises static entries from VRF config.
     *
     * Posted to the control scheduler, so it is safe to call from any thread.
     */
    void refresh();

    /**
     * @brief Adds or overwrites a dynamic ARP cache entry.
     *
     * Creates a COMPLETE entry with no timers armed and updates the data-plane
     * table directly. Unlike @ref completeArpEntry, this does not schedule
     * expiry/renewal timers or drain any packets queued for the address.
     *
     * @param targetIp Target IPv4 address.
     * @param targetMac Target MAC address.
     * @param proxy Adds the entry as a proxy entry.
     */
    void addArpEntry(types::IPv4Address targetIp, types::Mac targetMac, bool proxy = false);

    /**
     * @brief Adds a static arp entry to the arp cache table
     *
     * @param targetIp The target IP of the resolved arp entry.
     * @param targetMac The MAC of the resolved arp entry.
     * @param proxy Adds the entry as a proxy entry.
     */
    void addStaticArpEntry(types::IPv4Address targetIp, types::Mac targetMac, bool proxy = false);

    /**
     * @brief Removes a previously installed static ARP entry from the cache and data-plane table.
     *
     * @param ip The IPv4 address whose static entry should be removed.
     * @param proxy Removes the entry as a proxy entry.
     */
    void removeStaticArpEntry(types::IPv4Address ip, bool proxy = false);

    /**
     * @brief Resolves an IP address and sends a packet once resolved, queueing it if not.
     *
     * Sends immediately if the entry is already COMPLETE. Otherwise queues the
     * packet (dropped silently if the per-target queue is already at the
     * configured limit) and issues an ARP request, creating an INCOMPLETE entry
     * first if needed. A new entry is refused outright once the configured
     * incomplete-entry limit is reached. No-op if incomplete-ARP resolution is
     * disabled in config.
     *
     * @param targetIp The target IP address to resolve.
     * @param packetToSend The packet to be sent once the IP is resolved.
     */
    void resolveAndSend(types::IPv4Address targetIp, processing::PacketBuilder& packetToSend);

    /**
     * @brief Processes a received ARP reply and completes the matching cache entry.
     *
     * A gratuitous reply (sender == target) is ignored unless gratuitous ARP is
     * enabled, the service is running, routing is on, and the sender's MAC is
     * not the Ethernet broadcast address; it then creates a new entry if none
     * exists. A non-gratuitous reply for an unknown sender is dropped. An
     * existing COMPLETE entry is left untouched when sticky ARP is enabled, so
     * a later reply cannot override it.
     *
     * @param receivedReply The ARP reply header received from a peer.
     */
    void receiveReply(const packet::ArpHeader& receivedReply);

    /**
     * @brief Processes a received ARP request and replies if this router owns the target.
     *
     * Drops the request if ARP is configured AUTHORIZED-only and the sender has
     * no existing cache entry, or if the target/sender addresses are degenerate
     * (0.0.0.0 or identical). Otherwise answers when the target is this
     * interface's own address, a configured static proxy entry, or an address
     * this router has a route to but no next hop through the requesting
     * interface (proxy ARP, if enabled); any other target is ignored.
     *
     * @param request The arp header containing the request.
     * @param sourceMac The source mac of the router.
     */
    void receiveRequest(const packet::ArpHeader& request, types::Mac sourceMac);

    /**
     * @brief Retrieves the MAC address for a given IP address.
     * @param[out] out Buffer receiving the resolved MAC; written only on success.
     * @param ip The IP address to query.
     * @return True if @p out was filled, otherwise false.
     */
    bool getMac(uint8_t* out, types::IPv4Address ip);

    /**
     * @brief Shuts down the ARP service, terminating all threads and cleaning up resources.
     */
    void shutdown();

    /// @brief True once @ref shutdown has run.
    bool isShutdown();

private:
    interface::Interface& iface; ///< Pointer to the associated network interface.

    config::ArpRegistry& configs; ///< Per-interface ARP configuration (timeout, probe interval, etc.).
    Cache arpCache; ///< ARP cache mapping IPs to their entries; written only on the scheduler.

    // Scheduler-side cache access; dropEntry retires the entry, so never call it under an RCU guard.
    ArpCacheEntry* findEntry(types::IPv4Address ip) const;
    ArpCacheEntry& ensureEntry(types::IPv4Address ip);
    void dropEntry(types::IPv4Address ip);

    types::lockfree::UnorderedMap<types::IPv4Address, types::Mac> arpTable; ///< Dataplane ARP table mapping IPs to MAC.
    std::unordered_map<types::IPv4Address, types::Mac> proxyTable; ///< Proxy table for static entries.

    uint32_t incompletes = 0;

    std::atomic<bool> running; ///< Indicates whether the ARP service is active.

protected:

    /**
     * @brief Cancels all pending timers and proxy watchers, then clears both the
     *        control-plane cache and the data-plane ARP table.
     *
     * Must be called on the control scheduler.
     */
    void clear();

    /**
     * @brief Completes an incomplete arp entry to the arp cache table
     *
     * @param cache The cache entry being resolved.
     * @param targetMac The MAC of the resolved arp entry.
     */
    void completeArpEntry(ArpCacheEntry& cache, types::Mac targetMac);

    /**
     * @brief Cancels all timers for an entry and removes it from both the cache
     *        and the data-plane ARP table.
     *
     * @param ip The IPv4 address to remove.
     */
    void removeArpEntry(types::IPv4Address ip, bool proxy = false);

    /**
     * @brief Sends a unicast ARP probe to refresh a COMPLETE cache entry before it expires.
     *
     * Called by the renewal timer (at 80% of TIMEOUT). If a reply arrives, the entry
     * timers are reset via completeArpEntry(). If no reply arrives within PROBE_COUNT
     * probes the entry is removed.
     *
     * @param targetIp The IP address whose entry should be probed.
     */
    void renewArpEntry(types::IPv4Address targetIp);

public:
    /**
     * @brief Sends an ARP reply to a specified MAC and IP.
     * @param targetMac The recipient's MAC address.
     * @param targetIp The recipient's IP address.
     */
    void sendReply(types::Mac targetMac, types::IPv4Address targetIp);
protected:

    /**
     * @brief Sends an ARP request for a given IP.
     * @param targetIp The target IP address to resolve.
     * @param cache The cached ARP entry for this address.
     */
    void sendRequest(types::IPv4Address targetIp, ArpCacheEntry& cache);

    /**
     * @brief Builds and sends an ARP request via the Ethernet stack.
     *
     * Reserves an Ethernet frame (via `ethernet::reserve`), fills the ARP payload,
     * then calls `ethernet::build` to set the Ethernet header and enqueue the frame.
     * The source MAC is read from the interface; the Ethernet destination is broadcast.
     *
     * @param packet   PacketBuilder to write into.
     * @param sourceIp The sender's IPv4 address.
     * @param targetIp The target IPv4 address to resolve.
     */
    void arpRequest(processing::PacketBuilder& packet, types::IPv4Address sourceIp, types::IPv4Address targetIp);

    /**
     * @brief Builds and sends an ARP reply via the Ethernet stack.
     *
     * Reserves an Ethernet frame (via `ethernet::reserve`), fills the ARP payload,
     * then calls `ethernet::build` to set the Ethernet header and enqueue the frame.
     * The source MAC is read from the interface.
     *
     * @param packet    PacketBuilder to write into.
     * @param targetMac The recipient's MAC address.
     * @param sourceIp  The sender's IPv4 address.
     * @param targetIp  The recipient's IPv4 address.
     */
    void arpReply(processing::PacketBuilder& packet, types::Mac targetMac, types::IPv4Address sourceIp, types::IPv4Address targetIp);

    /**
     * @brief Processes queued packets for a resolved IP address and sends them to the resolved MAC address.
     * @param targetIp The resolved IP address.
     * @param mac The associated MAC address.
     */
    void processQueuedPackets(types::IPv4Address targetIp, types::Mac mac);

    /**
     * @brief Dispatches a single queued packet to the next build stage once its
     *        destination MAC has been resolved.
     *
     * @param builder The packet waiting for MAC resolution.
     * @param mac     The resolved destination MAC address.
     */
    void sendQueuedPacket(processing::PacketBuilder& builder, types::Mac mac);

    /**
     * @brief Sends an ARP request immediately and schedules a retry timer.
     *
     * For INCOMPLETE entries the retry interval is 1 second and the retry limit is
     * IP_ARP_INCOMPLETE_RETRY. For COMPLETE entries (renewal probes) the interval is
     * PROBE_INTERVAL and the limit is PROBE_COUNT. Removes the entry on exhaustion.
     *
     * @param targetIp The IP address to resolve.
     * @param entry    The cache entry for that address.
     */
    void scheduleRequest(types::IPv4Address targetIp, ArpCacheEntry& entry);

    core::Global& global;           ///< Global configuration and routing-enabled flag.
    core::ProcessQueue scheduler; ///< Control-plane scheduler; all cache mutations run here.
};
} // namespace infrastructure

#endif // ARP_H
