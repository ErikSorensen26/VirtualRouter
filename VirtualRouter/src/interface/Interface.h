/**
 * @file Interface.h
 * @brief Network interface: L2/L3 configuration, neighbor discovery, packet I/O.
 * @ingroup INTERFACE
 */

/**
 * @defgroup INTERFACE Network Interface
 * @brief Per-VRF network interface objects: L2/L3 config, ARP/NDP, and packet I/O pipelines.
 */

#ifndef INTERFACE_H
#define INTERFACE_H

// Standard includes
#include <atomic>
#include <IPAddress.h>
#include <ControlScheduler.h>

#include "infrastructure/Arp.h"
#include "infrastructure/Ndp.h"
#include "interface/configs/InterfaceConfigs.h"
#include "registry/show/data/Statistic.hpp"
#include "registry/show/stats/interface/InterfaceShow.h"

namespace core { class VirtualRouter; }
namespace config { struct InterfaceRegistry; }
namespace processing { class PacketBuilder; }
namespace qos::egress { class TxDistributor; }
namespace hardware { struct HwIfaceInfo; }
namespace routing::eigrp { struct EigrpInterfaceInstance; }
namespace routing::ospf { struct OspfInterfaceInstance; struct InterfaceConfigs; }
namespace services::dhcp { class DhcpClient; class Dhcpv6Client; }

class EigrpTest;

namespace interface
{
class MockInterface;
enum class StateChange : uint8_t;
enum class IPEvent : uint8_t;


/**
 * @struct InterfaceCreation
 * @brief Construction parameters for Interface objects binding to an
 *        already-created INTERFACE registry slot.
 *
 * Used by Global::addInterface(), which is called by the INTERFACE
 * applier once the Executor has created the registry slot; the Interface
 * (and InterfaceConfigs) bind to that pre-built registry rather than
 * creating their own.
 */
struct InterfaceCreation
{
    InterfaceType interfaceType;       ///< Interface kind (Ethernet, loopback, etc.), fixed for the object's lifetime.
    float interfaceId;                 ///< Interface number, including fractional sub-interface component (see @ref InterfaceKey).
    core::VirtualRouter& vrf;          ///< VRF that the interface will be initialized in.
    const hardware::HwIfaceInfo& info; ///< Hardware metadata (ifname, MAC, link type) resolved from the NIC.
    config::InterfaceRegistry& cfg;    ///< Registry slot already created for this interface.
    bool debug = false;                ///< Skips hardware/queue registration when true, for tests that construct an Interface without real NICs.
};

/**
 * @class Interface
 * @brief Represents a fully functional L2/L3 interface within a core::VirtualRouter (VRF).
 * @ingroup INTERFACE
 *
 * The Interface class integrates:
 * - Hardware bring-up/bring-down (via qos::TxQueueManager, RxQueueManager, and hardware::HardwareManager)
 * - L2 neighbor discovery (ARP for IPv4, NDP for IPv6)
 * - IP configuration management for IPv4 and IPv6
 * - Packet ingress and egress pipelines
 * - Per-interface state machines (shutdown, carrier, IP change events)
 *
 * ## Architectural Role
 * An Interface is the primary binding between:
 * - **Hardware NICs** (via qos::TxDistributor / Rx queues)
 * - **VRF control plane** (routing protocols, timers, forwarding logic)
 * - **Neighbor discovery processes** (ARP/NDP)
 *
 * Each interface belongs to exactly one VRF at a time, but may be moved to
 * another VRF using `setVRF()`, which performs a full operational reset.
 *
 * ## Concurrency Model
 * The Interface is highly concurrent:
 * - ARP and NDP may run their own timers, serialized on this interface's own
 *   @ref getScheduler "control scheduler".
 * - Packet ingress and egress run on separate hardware queues.
 * - IPv6 address structures are protected by `configs.ipMutex`.
 * - Interface state transitions occur under atomic flags.
 *
 * Packet I/O runs through the hardware queues via processIngress() /
 * enqueuePacket(), and StateChange (IF_READY, IF_DOWN) and IPEvent notifications
 * propagate into the control plane, especially EIGRP. See
 * docs/architecture/ARCHITECTURE.md for the full ingress/egress pipeline.
 *
 * ## Ownership
 * Interface owns:
 * - ARP/NDP protocol handler instances
 *
 * Interface does **not** own:
 * - The VRF it belongs to
 * - processing::PacketBuilder buffers (owned by the caller)
 * - Hardware queues (owned by qos::TxQueueManager/RxQueueManager)
 * - EIGRP/OSPF per-interface state, which those protocols attach externally
 *
 * @note A DHCPv4/DHCPv6 client member was planned but is not currently wired
 * in; the fields are commented out below.
 */
class Interface
{
    std::atomic<core::VirtualRouter*> routingInstance = nullptr; ///< VRF pointer (atomic for lock-free reads).
    core::ProcessQueue scheduler; ///< Control scheduler for control plane.
public:
    friend class MockInterface; ///< Test harness access for controlled interface testing.
    friend class EigrpTest; ///< Test harness access for controlled EIGRP testing.

    Interface(const Interface&) = delete;
    Interface& operator=(const Interface&) = delete;
    Interface(Interface&&) = delete;
    Interface& operator=(Interface&&) = delete;

    /**
     * @brief Constructs the interface, registers it with its VRF and (unless @ref debug) hardware, and starts its threads.
     *
     * Registers with the VRF's @ref interface::InterfaceManager, and unless @p cfgs.debug is
     * set, with the TX/RX queue managers and the hardware manager (link up/down control).
     * Calls @ref physicalShutdown(false) at the end, which starts the TX/RX hardware threads immediately. The interface is still administratively
     * shut down on return, with ARP and NDP not started by @ref shutdown.
     *
     * @param cfgs Construction parameters defining VRF, type, hardware metadata.
     */
    Interface(const InterfaceCreation& cfgs);

    /**
     * @brief Tears down hardware registration and VRF membership, then drains queued packets.
     *
     * Calls @ref cleanupInterface (stops hardware threads, removes this interface from its
     * VRF), then @ref drainQueuedPackets, then (unless @ref debug) deregisters from the TX/RX
     * queue managers and the hardware manager. The @ref arp and @ref ndp members are torn
     * down afterward, as ordinary member destruction.
     */
    MOCK ~Interface();

    /**
     * @brief Stops the hardware threads and removes this interface from its VRF's interface list.
     *
     * Called by the destructor.
     */
    void cleanupInterface();

    /**
     * @brief Drains ARP/NDP-queued PacketBuilders.
     *
     * Must run before `tx` is deleted, since a queued PacketBuilder's
     * `cancelFrame()` releases its frame back through `tx`. Called by
     * `~Interface()`; mock/test subclasses that delete `tx` themselves in
     * their own destructor body must call this first (their destructor body
     * runs before the base `~Interface()` body that normally does this).
     * Safe to call multiple times.
     */
    void drainQueuedPackets();

    // IP MANAGEMENT

    /**
     * @brief Assigns an IPv4 primary or secondary address, sends gratuitous ARP, and notifies subscribers.
     *
     * Sends two gratuitous ARP replies (RFC-typical duplication) if ARP is running on this
     * interface, then raises @ref interface::IPEvent::IPV4_READY (primary) or
     * @ref interface::IPEvent::IPV4_SECONDARY_READY (secondary) through the VRF's
     * @ref interface::InterfaceManager, which is what protocols such as EIGRP subscribe to.
     *
     * @param prefix    IPv4 address and prefix length to assign.
     * @param secondary Set the IP as a secondary address.
     * @return Always true.
     */
    MOCK bool setIPv4(const types::IPv4Prefix prefix, bool secondary = false);
    /**
     * @brief Classifies and assigns an IPv6 address, then starts Duplicate Address Detection on it.
     *
     * The address scope decides where it is stored: a link-local address replaces the interface's single link-local slot,
     * unique-local and global addresses are appended to their lists. Any other scope (e.g. multicast) is rejected.
     *
     * @param addr  IPv6 address and prefix length to assign.
     * @param eui64 Not used.
     * @return False if @p addr's scope is unsupported.
     * @note isLocalUnicast() matches 2000::/3 and isGlobalUnicast() matches fd00::/8, so global addresses land in the
     *       unique-local list and unique-local ones in the global list.
     */
    MOCK bool setIPv6(const types::IPv6Prefix& addr, bool eui64 = false);

    /**
     * @brief Marks an IPv6 address as ready once it has passed DAD.
     *
     * @param addr The tentative address that completed Duplicate Address Detection.
     */
    void setIPv6Ready(const types::IPv6Prefix& addr);

    /**
     * @brief Removes one IPv4 address and raises IPV4_DEL for it.
     *
     * @param secondary Secondary address to remove, or null to remove the primary.
     */
    void removeIPv4(const types::IPv4Prefix* secondary = nullptr);

    /**
     * @brief Remove all IPv4 addresses from this interface.
     */
    void removeAllIPv4();

    /**
     * @brief Remove a specific IPv6 address or the link-local address.
     *
     * @param ip Optional IPv6 address; if null, removes the link-local.
     */
    void removeIPv6(const types::IPv6Prefix* ip = nullptr);

    /**
     * @brief Removes every unique-local and global address, and optionally the link-local one.
     *
     * Each is removed as by @ref removeIPv6, which raises the matching event and withdraws the connected route.
     *
     * @param local Also remove the link-local address.
     */
    void removeAllIPv6(bool local = false);

    /**
     * @brief Retrieve all tentative IPv6 addresses currently undergoing DAD.
     *
     * Used by ND to determine which addresses require resolution.
     *
     * @return Vector of IPv6 addresses in tentative state.
     */
    std::vector<std::array<uint8_t, 16>> getTentativeAddress();

    /**
     * @brief Marks a duplicate IPv6 address invalid; it stays in the configuration.
     *
     * Called after ND reports a conflict. A conflicting link-local address also raises IPV6_LL_CONFLICT.
     *
     * @param address The duplicate IPv6 address.
     */
    void markAddressDuplicate(types::IPv6Prefix address);

    // INTERFACE STATE

    /**
     * @brief Administratively shuts down or brings up ARP/NDP and notifies subscribers.
     *
     * No-op if already in the requested state. Shutting down stops ARP and (if IPv6 unicast
     * routing is enabled) NDP, then raises @ref interface::StateChange::IF_DOWN. Bringing up
     * restarts both, replays suppressed address announcements via
     * @ref reannounceAddresses, then raises @ref interface::StateChange::IF_READY. This does
     * not touch the TX/RX hardware threads; see @ref physicalShutdown for that.
     *
     * @param shut True = shutdown, False = enable.
     */
    MOCK void shutdown(bool shut);

    /**
     * @brief Refreshes ARP, and NDP if it is running.
     *
     * Does not touch the IP address configuration.
     */
    void reset();


    /**
     * @brief Starts or stops the TX/RX hardware threads.
     *
     * No-op if already in the requested state. Distinct from @ref shutdown, which is the
     * administrative on/off switch for ARP/NDP; this is the hardware-facing switch for the
     * queue threads. @ref hardware::HardwareManager's link-event handler calls this with the
     * carrier state inverted (carrier down -> @p carrier true) when the NIC's link state changes.
     *
     * @param carrier True stops the threads (carrier/link down); false starts them.
     */
    void physicalShutdown(bool carrier);

    /**
     * @brief Encapsulates @p packetInfo into an Ethernet frame, overwriting the destination MAC, and pushes it to the TX queue.
     *
     * No-op while the queue threads are stopped (see @ref physicalShutdown).
     *
     * @param packetInfo processing::PacketBuilder containing L3/L4/L2 details.
     * @param mac Destination MAC to overwrite into the Ethernet header.
     */
    MOCK void enqueuePacket(processing::PacketBuilder& packetInfo, uint64_t mac);

    /**
     * @brief Encapsulates @p packetInfo into an Ethernet frame and pushes it to the TX queue.
     *
     * Unlike the two-argument overload, the destination MAC is whatever @c encapsulate()
     * itself writes into the header; nothing here overwrites it.
     * No-op while the queue threads are stopped (see @ref physicalShutdown).
     *
     * @param packetInfo processing::PacketBuilder containing L3/L4/L2 details.
     */
    MOCK void enqueuePacket(processing::PacketBuilder& packetInfo);

    // VRF MANAGEMENT
    /**
     * @brief Get the VRF the interface currently belongs to.
     *
     * @return core::VirtualRouter* Pointer to VRF (atomic load, lock-free).
     */
    core::VirtualRouter* getVRF();

    /**
     * @brief Reassigns this interface to a new VRF; a no-op if @p vrf is the current one.
     *
     * Shuts the interface down first if it was up, removes its IPv4 addresses and its unique-local and global IPv6 addresses (see @ref removeAllIPv6), moves it between
     * the two @ref interface::InterfaceManager entries, then brings it back up if it was up before.
     *
     * @param vrf Target VRF.
     * @return True if reassigned, false if the VRF was unchanged.
     */
    bool setVRF(core::VirtualRouter* vrf);

    /**
     * @brief Returns the control-plane scheduler owned by this interface.
     *
     * ARP and NDP work
     * is serialized through this queue. Callers obtain a @ref core::ProcessQueue
     * from it via @c ref().
     *
     * @return The scheduler.
     */
    core::ProcessQueue& getScheduler() { return scheduler; }

    std::atomic<bool> shutdownFlag = true; ///< Administrative shutdown flag.
    std::atomic<bool> carrierFlag = false; ///< Physical carrier status flag.

    InterfaceConfigs configs; ///< IP addressing and protocol configuration.

    infrastructure::Arp arp; ///< ARP module instance (ipv4).
    infrastructure::Ndp ndp; ///< NDP module instance (ipv6).

    [[= ::show::Statistic{}]] ::show::interfaces::Interface stat; ///< What the interface shows read, through Global's stat; must stay public for show::statOf.

    // DHCP CLIENT STATE

    //services::dhcp::DhcpClient* dhcp = nullptr; ///< DHCPv4 client instance.
    //services::dhcp::Dhcpv6Client* dhcpv6 = nullptr; ///< DHCPv6 client instance.

    // RUNNING MANAGEMENT

    /// @brief Stops this interface's TX/RX queue threads. Does not touch ARP/NDP or the hardware manager.
    void stopThreads();

    /// @brief Starts this interface's TX/RX queue threads and brings the underlying NIC link up via @ref hardware::HardwareManager.
    MOCK void startThreads();

    qos::egress::TxDistributor* tx = nullptr; ///< Egress object for packet sending.

    // INGRESS

    /**
     * @brief Main ingress handler for packets arriving from NIC.
     *
     * Decodes packet into internal PacketInfo representation and forwards to L3/L4 stack.
     *
     * @param packet Raw packet bytes.
     * @param size   Total packet length.
     */
    void processIngress(uint8_t* packet, size_t size);

    std::atomic<uint64_t> rxFrames{0}; ///< Total frames delivered by the ingress ring.

private:
    // STATE MANAGEMENT

    /// @brief Notifies the VRF's @ref interface::InterfaceManager of an IP-address-level event (e.g. IPV4_READY).
    void stateChange(IPEvent state, const types::IPPrefix& addr);

    /// @brief Notifies the VRF's @ref interface::InterfaceManager of an administrative state change (e.g. IF_DOWN).
    void stateChange(StateChange state);

    /**
     * @brief Replays address announcements suppressed while the interface was down.
     *
     * `setIPv4`/`setIPv6` only broadcast gratuitous ARP or kick off NDP DAD when the
     * interface is administratively up at the moment the address is configured; while
     * shut down, ARP is not "running" and `Ndp::duplicateAddressDetection` bails out on
     * `shutdownFlag`. Addresses configured during that window would otherwise sit
     * unannounced/tentative forever, since bring-up alone never revisits them. Called
     * from `shutdown(false)` to replay gratuitous ARP for the configured IPv4 addresses
     * and restart DAD for any IPv6 address still tentative.
     */
    void reannounceAddresses();

    bool debug; ///< Copied from @ref InterfaceCreation::debug; skips hardware/queue-manager registration when true.

    std::atomic<bool> threadsRunning; ///< True while the Rx/Tx queue threads are running.
};
} // namespace interface

#endif // INTERFACE_H

