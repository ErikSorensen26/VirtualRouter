/**
 * @file EigrpInterface.h
 * @brief Per-interface EIGRP state and packet handling.
 * @ingroup EIGRP_INTERFACE
 */

/**
 * @defgroup EIGRP_INTERFACE EIGRP Interface
 * @ingroup EIGRP
 * @brief Per-interface EIGRP state: metrics, timers, auth, route aggregation, topology control.
 */

#ifndef EIGRP_INTERFACE_H
#define EIGRP_INTERFACE_H

#include <IPAddress.h>
#include <unordered_map>
#include <deque>
#include <atomic>
#include <memory>
#include <set>
#include <vector>

#include "AuthHandler.h"
#include "InterfaceMetrics.h"
#include "InterfaceTimers.h"
#include "RouteAggregator.h"
#include "TopologyController.h"
#include "eigrp/rtp/ReliableTransport.h"
#include "eigrp/rtp/NeighborTable.h"
#include "registry/config/router/EigrpInterfaceRegistry.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/FieldAccessor.hpp"
#include "registry/show/data/Statistic.hpp"
#include "registry/show/stats/eigrp/EigrpInterfaceShow.h"

namespace interface { class Interface; class InterfaceConfigs; }
namespace config { class EigrpRegistry; }
namespace show::eigrp { struct Interface; struct Eigrp; }

class Internal_EigrpTest;


namespace routing::eigrp
{
class Eigrp;

/**
 * @brief Encapsulates all per-interface EIGRP state for a single network
 *        interface.
 *
 * @c EigrpInterface is the central object for one EIGRP-enabled interface.
 * It owns the @c ReliableTransport (RTP), @c NeighborTable, @c InterfaceTimers,
 * @c TopologyController, @c RouteAggregator, @c InterfaceMetrics, and
 * @c AuthHandler subsystems.  It is created by @c InterfaceManager when the
 * interface is brought up under the EIGRP process and destroyed when it is
 * removed.
 *
 * Dampening state (suppression flag, restart counter,
 * change history) is also kept here to rate-limit flapping interfaces.
 *
 * @ingroup EIGRP_INTERFACE
 */
class EigrpInterface
{
public:
    /**
     * @brief Constructs an EigrpInterface and initialises all subsystems.
     * @param eigrpSystem The owning EIGRP process.
     * @param ifaceReg    Registry reference holding the per-interface config.
     * @param interface   The underlying network interface object.
     */
    EigrpInterface(Eigrp& eigrpSystem, config::EigrpInterfaceRegistry& ifaceReg, interface::Interface& interface);

    /**
     * @brief Tears down timers and removes all neighbors before destruction.
     */
    ~EigrpInterface();

    EigrpInterface(const EigrpInterface&) = delete;
    EigrpInterface& operator=(const EigrpInterface&) = delete;

    EigrpInterface(EigrpInterface&&) = delete;
    EigrpInterface& operator=(EigrpInterface&&) = delete;

    const interface::InterfaceKey interfaceKey; ///< Unique key identifying this interface within the EIGRP process. Immutable after construction.

    /**
     * @brief Schedules @ref setPassive on the process queue.
     *
     * Config-change entry point for this interface's `passive-interface` setting. Safe to call from any thread.
     *
     * @param passive True to make the interface passive, false to restore normal operation.
     */
    void enqueueSetPassive(bool passive);

    /**
     * @brief Schedules a shutdown/no-shutdown of this interface on the process queue.
     *
     * Config-change entry point. Safe to call from any thread.
     *
     * @param shut True to shut down the interface, false to bring it back up.
     */
    void enqueueSetShutdown(bool shut);

    /**
     * @brief Schedules installing or withdrawing one summary address on the process queue.
     *
     * Config-change entry point. Safe to call from any thread.
     *
     * @param prefix  Summary prefix.
     * @param leakMap Not used.
     * @param add     True to install the summary, false to withdraw it.
     */
    void enqueueSetSummary(types::IPPrefix prefix, std::optional<std::string> leakMap, bool add);

private:
    friend class ::Internal_EigrpTest;

    friend class Eigrp;
    friend class InterfaceManager;
    friend class GlobalAggregator;
    friend class EigrpTopology;
    friend class DualEngine;
    friend class NeighborTable;
    friend class Neighbor;
    friend class RouteAggregator;
    friend class InterfaceMetrics;
    friend class InterfaceTimers;
    friend class TopologyController;
    friend class ReliableTransport;
    friend class EigrpPacketBuilder;
    friend class TLVBuilder;
    friend struct ::show::eigrp::Interface; // reads upNeighbors for `show eigrp interfaces`
    friend struct ::show::eigrp::Eigrp;     // reads upNeighbors for `show eigrp neighbors`

    /**
     * @brief Registers a neighbor formed on this interface in the owning
     *        process's global neighbor map.
     * @param neighborIp IP address of the new neighbor.
     * @param neighbor   Pointer to the @ref Neighbor object; must outlive the registration.
     */
    void addGlobalNeighbor(const types::IPAddress& neighborIp, Neighbor* neighbor);

    /**
     * @brief Removes a neighbor formed on this interface from the owning
     *        process's global neighbor map.
     * @param neighborIp IP address of the neighbor to remove.
     */
    void delGlobalNeighbor(const types::IPAddress& neighborIp);

    /**
     * @brief Puts the interface into or out of passive mode.
     *
     * Entering it tears down every neighbor and stops sending Hellos; the connected prefix is still advertised.
     *
     * @param passive True to make the interface passive.
     */
    void setPassive(bool passive);

    /**
     * @brief Puts the interface into or out of EIGRP shutdown.
     *
     * On shutdown, tears down every neighbor, stops sending Hellos and withdraws this interface's connected routes from
     * the topology. On resume, re-announces them and restarts Hellos. Unlike @ref setPassive it also withdraws the
     * connected routes.
     *
     * @param shut True to shut the interface down.
     */
    void setShutdown(bool shut);

    /**
     * @brief Enables or disables EIGRP multicast on this interface; disabling also removes the multicast neighbors.
     *
     * @param state True to enable multicast.
     * @warning Passing true while multicast is already enabled disables it.
     */
    void setMulticast(bool state);

    /**
     * @brief The EIGRP multicast group address bytes for this process's address family, used when building multicast
     *        packets.
     *
     * @return The address bytes, or nullptr while multicast is disabled.
     */
    const uint8_t* multicastEnabled();

    /**
     * @brief Notifies the interface that one or more routes have changed and
     *        schedules incremental Update packets to neighbors.
     * @param changedRoutes Routes whose metrics or reachability have changed.
     */
    void notifyRoutingChange(const std::vector<const RouteInfo*>& changedRoutes);

    /**
     * @brief Starts the dampening interval timer if MAXIMUM_PREFIX_DAMPENING is set.
     */
    void startDampening();

    /**
     * @brief Counts a prefix, and suppresses the interface if the recorded route changes reach DAMPENING_CHANGE_PERCENT
     *        of MAXIMUM_PREFIX.
     */
    void triggerDampeningOnRouteChange();

    /**
     * @brief Lifts suppression if the interface is suppressed, clearing its change history and prefix count; arms the
     *        restart timer while the restart limit is not reached.
     */
    void checkDampeningStatus();

    /**
     * @brief Records a route change and drops those older than the dampening interval.
     *
     * @return True if the interface is not suppressed, or if dampening is disabled (nothing is recorded then).
     */
    bool recordDampeningEvent();

    /**
     * @brief Dampening reset timer: runs @ref checkDampeningStatus.
     */
    void onDampeningResetExpire();

    /**
     * @brief Dampening restart timer: zeroes the restart counter, prefix count and change history.
     */
    void onDampeningRestartExpire();

    /**
     * @brief Dampening interval tick: re-arms the timer and suppresses the interface if the change percentage has been
     *        reached.
     */
    void onDampeningIntervalExpire();

    /**
     * @brief Returns @c true when packet-level authentication is active on
     *        this interface.
     */
    bool isAuthEnabled() const
    {
        return configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().load() != config::EigrpAuthType::NONE;
    }

    /**
     * @brief Returns the owning process's raw configuration registry.
     *
     * One-hop relay for subsystems that only ever see an @c EigrpInterface&
     * (InterfaceTimers, TopologyController, RouteAggregator, InterfaceMetrics,
     * the packet-builder helpers): they reach process-level config through
     * this rather than being friended to @c Eigrp directly.
     *
     * @return The process registry.
     */
    const config::EigrpRegistry& getConfigs() const;

    /**
     * @brief Returns the current Router ID of the owning process, in host
     *        byte order. See @ref getConfigs for why this relays
     *        through @c EigrpInterface instead of exposing @c Eigrp directly.
     */
    uint32_t routerID() const;

    /**
     * @brief Returns the Virtual Router ID carried in EIGRP packets for the
     *        owning process. See @ref getConfigs.
     */
    uint16_t getVirtualRouterID() const;

    config::EigrpInterfaceRegistry& configs; ///< Registry-backed configuration for this interface.

    // RUNTIME STATE (not persisted in registry)
    std::atomic<bool> multicastEnabledFlag{true};  ///< Whether multicast is currently enabled.
    std::atomic<uint64_t> localMetric{0};           ///< Composite metric contribution from this interface.
    std::atomic<uint8_t> DSCP{0};                   ///< DSCP marking applied to outgoing EIGRP packets.
    std::vector<types::IPPrefix> pendingSummaryRoutes; ///< Summary routes waiting to be installed.
    bool isPointToPoint{false};                     ///< True when the interface is a point-to-point link.

    std::unordered_map<TLVType, std::unordered_set<types::IPAddress>> tlvTypes; ///< TLV types supported per neighbor address.

    std::set<types::IPPrefix> connectedRoutes; ///< Directly connected prefixes on this interface.

public:
    [[= ::show::Statistic{}]] ::show::eigrp::Interface stat; ///< What `show eigrp interfaces` reads; reached through the process registry's af-interface list, so it must stay public.
private:
    std::set<Neighbor*> upNeighbors;                         ///< Adjacencies currently UP here, kept by Neighbor::setState.

    types::IPAddress ifaceAddress; ///< Primary IP address of this interface.

    Eigrp& process; ///< Owning EIGRP process.

    interface::Interface* currentInterface; ///< Pointer to the current network interface.
    interface::InterfaceConfigs* currentInterfaceInfo; ///< Pointer to the current interface's IP information.

    ReliableTransport rtp;       ///< Reliable Transport Protocol engine for this interface.
    TopologyController topology; ///< Processes received routes and drives DUAL on this interface.
    NeighborTable ntable;        ///< Per-interface EIGRP neighbor table.
    AuthHandler auth;            ///< Authentication TLV handler.
    InterfaceMetrics metrics;    ///< Composite metric computation for this interface.
    RouteAggregator aggregator;  ///< Per-interface summary route manager.
    InterfaceTimers tmgr;        ///< Hello and hold timer management.

    /**
     * @brief State touched only by @c EigrpInterface's own methods.
     *
     * Unlike the rest of this class's private surface, nothing outside
     * @c EigrpInterface.cpp — not even the friended collaborator classes —
     * reads or writes these members. Mirrors @c OspfInterface::Private.
     */
    struct Private
    {
    private:
        friend class EigrpInterface;

        double penalty = 0;                              ///< Unused; nothing reads or writes it.
        std::atomic<uint32_t> prefixCount = 0;           ///< Number of prefixes currently tracked on this interface.
        uint8_t restartCounter = 0;                      ///< Number of dampening restart cycles completed.
        std::atomic<bool> isSupressed = false;           ///< True while this interface is dampening-suppressed.
        std::deque<std::chrono::steady_clock::time_point> routeChangeTimes; ///< Timestamps of recent route change events.
    } priv;
};
} // namespace routing::eigrp

#endif // EIGRP_INTERFACE_H
