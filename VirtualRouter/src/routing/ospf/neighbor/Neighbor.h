/**
 * @file Neighbor.h
 * @brief OSPF neighbor: adjacency state machine, sequence tracking, and retransmission.
 * @ingroup OSPF_NEIGHBOR
 */

/**
 * @defgroup OSPF_NEIGHBOR OSPF Neighbor
 * @ingroup OSPF
 * @brief Neighbor adjacency state machine, neighbor table, and retransmission tracking.
 */

#ifndef OSPF_NEIGHBOR_H
#define OSPF_NEIGHBOR_H

#include <memory>
#include <atomic>
#include <chrono>
#include <optional>
#include <IPAddress.h>

#include "ospf/transmission/OspfPacket.hpp"
#include "ospf/database/LsaKey.hpp"
#include "ospf/neighbor/Retransmission.hpp"
#include "registry/show/stats/ospf/OspfNeighborShow.h"
#include "registry/show/data/Statistic.hpp" // IWYU pragma: keep
#include "utils/text/TextAnnotations.hpp"

namespace routing::ospf
{
struct LsaKey;
class Retransmission;
class OspfInterfaceBase;
class InterfaceTimers;

/**
 * @brief Represents a single OSPF adjacency peer on one interface.
 * @ingroup OSPF_NEIGHBOR
 *
 * `Neighbor` models the RFC 2328 §10 / RFC 5340 neighbor data structure. Each
 * instance tracks:
 * - **State machine** — the adjacency progresses through Down → Init →
 *   2-Way → ExStart → Exchange → Loading → Full.
 * - **DB exchange** — the master/slave role, current DBD sequence number,
 *   and the last DBD packet awaiting acknowledgment.
 * - **Retransmission** — owns a `Retransmission` object that holds the
 *   per-neighbor LSU and LSR retransmission lists.
 * - **DR/BDR election data** — the neighbor's declared DR and BDR at the
 *   time the last Hello was received.
 *
 * ## Architectural Role
 * `Neighbor` is the leaf object in the OSPF ownership tree:
 * `OspfProcess → Area → OspfInterfaceBase → NeighborTable → Neighbor`.
 * The rest of the protocol (flooding, SPF, LSA origination) interacts with
 * neighbors indirectly through `NeighborTable` and `OspfInterfaceBase`.
 *
 * ## Lifecycle & Ownership
 * Neighbors are created by `NeighborTable::createNeighbor` and destroyed by
 * `NeighborTable::deleteNeighbor`. A neighbor is non-copyable and non-movable
 * because `Retransmission` holds back-references to the owning process and
 * interface.
 *
 * ## Concurrency Model
 * `dr`, `bdr`, `lastAuthSeq`, `currentSeq`, `priority`, `inactivityTimerId`,
 * and `isTransit` are `std::atomic`. Received packets are handled
 * on the process scheduler thread (see OspfProcess::handleIncomingPacket).
 *
 * @warning `setState` must only be called from the OSPF process scheduler
 * thread. Driving state transitions from multiple threads without
 * synchronisation will corrupt the state machine.
 *
 * @see NeighborTable
 * @see Retransmission
 */
class Neighbor
{
public:
    /**
     * @brief RFC 2328 §10.1 neighbor state.
     *
     * Values are ordered so that higher numeric values represent more
     * advanced adjacency stages.
     */
    enum class State
    {
        DOWN     , ///< No Hello received; neighbor is inactive.
        ATTEMPT  , ///< Hello has been sent; used on NBMA networks before any response.
        INIT     , ///< Hello received but this router's RID not yet in neighbor's Hello.
        TWOWAY [[= utils::Label{"2WAY"}]] , ///< Bidirectional communication established; DR/BDR election eligible.
        EXSTART  , ///< Master/slave negotiation in progress; first DBD exchange.
        EXCHANGE , ///< Exchanging database description packets.
        LOADING  , ///< Requesting LSAs missing from the local LSDB.
        FULL     , ///< Adjacency complete; databases are synchronized.
    };

    /**
     * @brief Master/slave role negotiated during the ExStart state.
     */
    enum class Role
    {
        SLAVE,  ///< This router is the slave; echoes the master's DBD sequence numbers.
        MASTER, ///< This router drives the DBD sequence numbers.
        NONE,   ///< Role not yet determined (before ExStart).
    };

    /**
     * @brief Constructs a neighbor in the Down state with a random initial DBD sequence number.
     *
     * @param iface      The interface on which this neighbor was discovered.
     * @param tmgr       The interface timer manager that owns its timers.
     * @param rid        The neighbor's OSPF Router ID.
     * @param neighborIp The neighbor's IP address (source of Hello packets).
     * @param unicast    True if this is a statically configured unicast neighbor.
     */
    explicit Neighbor(OspfInterfaceBase& iface, InterfaceTimers& tmgr,
                      uint32_t rid, types::IPAddress& neighborIp,
                      bool unicast = false);

    /**
     * @brief Destroys the neighbor.
     *
     * Cancels all in-flight retransmission timers and the inactivity timer
     * before releasing resources.
     */
    ~Neighbor();

    Neighbor(const Neighbor&) = delete;
    Neighbor& operator=(const Neighbor&) = delete;
    Neighbor(Neighbor&&) = delete;
    Neighbor& operator=(Neighbor&&) = delete;

    // STATE

    /**
     * @brief Returns the neighbor's current RFC 2328 §10.1 state-machine state.
     *
     * Progression runs Down → Init → 2-Way → ExStart → Exchange → Loading →
     * Full; routing information from this neighbor is only trusted once the
     * adjacency reaches Full.
     *
     * @return The state.
     */
    State getState() const { return state; }

    /**
     * @brief Moves the neighbor towards state @p s and runs the actions that go with it.
     *
     * DOWN also clears retransmission state and flushes the LSAs the neighbor originated. TWOWAY goes on to EXSTART,
     * except on a broadcast or non-broadcast network when the neighbor claims neither DR nor BDR. EXCHANGE is only
     * entered from EXSTART, LOADING from EXCHANGE (going straight to FULL with nothing to request), and FULL from
     * EXCHANGE or LOADING; any other such request is ignored.
     *
     * @param s  The requested state.
     * @return   True if the state changed.
     *
     * @warning Must only be called from the OSPF process scheduler thread.
     */
    bool setState(State s);

    // ROLE

    Role getRole() { return role; }
    void setRole(Role r) { role = r; }
    bool isMaster() { return getRole() == Role::MASTER; }

    /**
     * @brief Picks a new random DBD sequence number and clears @c currentDbd.
     */
    void resetDbExchange();

    OspfInterfaceBase& getIface() const { return iface; }


    std::atomic<uint32_t> dr{0};  ///< DR router ID declared in the neighbor's last Hello.
    std::atomic<uint32_t> bdr{0}; ///< BDR router ID declared in the neighbor's last Hello.

    /**
     * @brief Returns true if this neighbor is claiming to be the DR on the segment.
     */
    bool isDr() { return dr.load(std::memory_order_relaxed) == routerID; }

    /**
     * @brief Returns true if this neighbor is claiming to be the BDR on the segment.
     */
    bool isBdr() { return bdr.load(std::memory_order_relaxed) == routerID; }

public:
    std::optional<LsaKey> currentDbd = std::nullopt; ///< Database exchange cursor: the last LSDB key described in a DBD; empty when nothing is left to describe.

    const types::IPAddress ipAddress; ///< Neighbor's IP address; source address of Hello packets.
    const bool unicast{false};        ///< True for statically configured NBMA unicast neighbors.
    const uint32_t routerID;          ///< Neighbor's OSPF Router ID.
    const uint16_t mtu;               ///< The local transmit interface's MTU at creation (0 for a virtual link); a received DBD's MTU is checked against it.
    uint32_t neighborInterfaceId = 0; ///< OSPFv3 interface ID reported by the neighbor (used in LSA cross-referencing).

    std::atomic<uint32_t> lastAuthSeq{0}; ///< Last authentication sequence number seen; guards against replay.
    std::atomic<uint32_t> currentSeq;    ///< Current DBD sequence number (master: own counter; slave: echo of master).
    std::atomic<uint8_t> priority;       ///< Neighbor's router priority as declared in its Hello.

    // TIMERS
    std::atomic<uint32_t> inactivityTimerId{0}; ///< Active dead-interval timer ID; 0 when not running.

    // RETRANSMISSION

    Retransmission& getRtr() { return rtr; }
    const Retransmission& getRtr() const { return rtr; }

    std::atomic<bool> isTransit{true}; ///< The router bit last read from the neighbor's options; true until one says otherwise.

    std::atomic<bool> resyncRequested{false}; ///< One-shot LLS resync request (RFC 4811/4812); consumed by the next unicast Hello built for this neighbor.

    std::atomic<bool> helpingRestart{false};  ///< True while this router is acting as a graceful-restart helper for this neighbor (RFC 3623).
    std::chrono::steady_clock::time_point helperDeadline{}; ///< Wall-clock time the current helper-mode grace period ends.

    /// What `show ip ospf neighbor` reads. It lives and dies with the neighbor; `mutable` because a show only ever holds a const neighbor.
    [[= ::show::Statistic{}]] mutable ::show::ospf::Neighbor stat{*this};

private:
    State state = State::DOWN;
    Role role = Role::NONE;

    Retransmission rtr;       ///< Holds LSU and LSR retransmission lists for this neighbor.
    OspfInterfaceBase& iface;
    InterfaceTimers& tmgr;
};

} // namespace routing::ospf

#endif // OSPF_NEIGHBOR_H
