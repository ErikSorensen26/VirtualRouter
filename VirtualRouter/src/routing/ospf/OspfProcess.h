/**
 * @file OspfProcess.h
 * @brief Core OSPF process object owning areas, interfaces, RIB, and scheduler.
 * @ingroup OSPF
 */

/**
 * @defgroup OSPF OSPF
 * @ingroup ROUTING
 * @brief OSPFv2 (RFC 2328) and OSPFv3 (RFC 5340) dual-stack implementation.
 */

#ifndef OSPF_H
#define OSPF_H

#include <array>
#include <memory>
#include <vector>

#include "registry/show/data/Statistic.hpp"
#include "registry/show/stats/ospf/OspfShow.h"

#include <ControlScheduler.h>

#include "ospf/interface/InterfaceManager.h"
#include "ospf/area/Area.h"
#include "ospf/topology/RoutingTable.h"
#include "ospf/topology/TopologyTable.h"
#include "ospf/abr/InterOriginator.h"
#include "ospf/asbr/ExternalOriginator.h"
#include "ospf/abr/InterRouteManager.h"
#include "ospf/asbr/ExternalRouteManager.h"

namespace core { class VirtualRouter; }
namespace show::ospf { struct Ospf; }
namespace config { struct OspfRegistry; }

/**
 * @namespace routing::ospf
 * @brief OSPFv2/v3 protocol implementation: processes, areas, interfaces, neighbors, LSDB, and SPF.
 *
 * The top-level entry point is @ref OspfProcess.  OSPFv3 dual-stack operation
 * is coordinated through @ref Ospfv3Instance, which owns one OspfProcess per
 * address family.  All SPF and LSA work is serialized through each process's
 * internal scheduler (@ref core::ProcessQueue).
 */
namespace routing::ospf
{
class Topology;
class OspfInterfaceBase;
class VirtualLink;
struct RouteManagerUtility;

/**
 * @brief Container that pairs the IPv4 and IPv6 @ref OspfProcess instances for an OSPFv3 deployment.
 * @ingroup OSPF
 *
 * OSPFv3 is address-family-aware: the same protocol machinery runs separately
 * for IPv4 (AF=IPv4, using OSPFv3 encoding) and IPv6.  This struct
 * holds both halves.
 *
 * Held by value in the VirtualRouter, which creates the processes;
 * the instance owns them and its destructor deletes whichever remain.
 * The default VRF's instance is also the context of the `router ospfv3` registry.
 */
struct Ospfv3Instance
{
    /// @brief An instance with no processes yet, in the VRF @p vrf.
    explicit Ospfv3Instance(core::VirtualRouter& vrf) : routingInstance(vrf) {}

    core::VirtualRouter& routingInstance; ///< The VRF holding the instance.
    OspfProcess* ipv4 = nullptr; ///< OSPFv3 process handling the IPv4 address family.
    OspfProcess* ipv6 = nullptr; ///< OSPFv3 process handling the IPv6 address family.
    [[= ::show::Statistic{}]] ::show::ospf::Ospfv3 stat{*this}; ///< What `show ospfv3` reads.

    ~Ospfv3Instance();
};

/**
 * @brief Single OSPF routing process owning one set of areas, interfaces, RIB, and scheduler.
 * @ingroup OSPF
 *
 * An OspfProcess models the RFC 2328 / RFC 5340 concept of an OSPF routing
 * process running inside a VRF.  One process may cover many areas.  The
 * process is parameterized by address family and protocol version at runtime
 * (`isV3`) and by policy type at the template call sites (PolicyV2 / PolicyV3).
 *
 * Each instance contains:
 * - An @ref InterfaceManager tracking all OSPF-enabled interfaces in the VRF.
 * - A map of @ref Area objects, one per configured OSPF area.
 * - An @ref OspfRib holding SPF-computed routes before they are installed into
 *   the global routing table.
 * - An internal @ref core::ProcessQueue (`scheduler`) that serializes all
 *   LSA processing, SPF runs, and origination work.
 * - The process-scoped role objects: @ref InterOriginator /
 *   @ref InterRouteManager (ABR) and @ref ExternalOriginator /
 *   @ref ExternalRouteManager (ASBR, which also owns the process-wide
 *   external LSDB).
 *
 * ## Architectural Role
 * OspfProcess sits between the VirtualRouter (which owns the process) and the
 * per-area machinery (Area, IntraOriginator, FloodManager).  It is the sole
 * authority for router-wide state: ABR/ASBR flags, summary origination across
 * areas, and redistribution of external routes into OSPF.
 *
 * ## Lifecycle & Ownership
 * Created and destroyed by the VirtualRouter framework.  Construction
 * subscribes to interface-up/down and IP-ready/deleted events so the process
 * reacts to hardware changes without polling.  Destruction must drain the
 * scheduler before the Area or InterfaceManager destructors run.
 *
 * ## Concurrency Model
 * All mutable state (areas, rib, the external LSDB) is accessed exclusively
 * on the scheduler thread.  The exceptions are the immutable `isV3` flag, the atomic router
 * id, and configuration reads via `configs`, which are lock-free by design.
 *
 * @warning Do not access the areas, the external LSDB, or `rib` from outside
 * the scheduler thread.  Doing so races with ongoing SPF computation or LSA
 * flooding and will silently corrupt routing state.
 *
 * @see Area, InterfaceManager, OspfRib, InterOriginator, ExternalOriginator
 */
class OspfProcess
{
    friend ::Internal_OspfTest;
    friend ::OspfBenchmarkTest;
public:

    /**
     * @brief Constructs an OSPF process.
     * @ingroup OSPF
     *
     * Subscribes to interface-up, interface-down, IP-ready, and IP-deleted
     * events on the owning VRF so the process automatically brings interfaces
     * in and out of OSPF as the hardware state changes.
     *
     * @param reg   Config registry holding state for the ospf process.
     * @param isV3  True if this process runs OSPFv3 packet encoding (RFC 5340).
     * @param procId Process identifier (shown in show commands and used as config key).
     * @param af    Address family this process services (IPv4 or IPv6).
     * @param vrf   Owning VirtualRouter; must outlive this process.
     */
    OspfProcess(config::OspfRegistry& reg, bool isV3, uint16_t procId, types::AddressFamily af, core::VirtualRouter* vrf);

    /**
     * @brief Destroys the OSPF process.
     *
     * Unsubscribes from the VRF interface events, cancels every area's timers, releases the schedulers, then deactivates
     * every interface.
     */
    ~OspfProcess();

    /**
     * @brief Schedules a reset of every area on the process queue.
     *
     * Each area reloads its type, resets neighbors, floods its LSDB entries at MaxAge, clears the LSDB and re-originates.
     * Useful after a change that needs full re-convergence (e.g. a Router ID change).
     */
    void enqueueReset();

    /**
     * @brief Begins graceful restart (RFC 3623) on every owned interface.
     *
     * Originates a Grace-LSA on each interface
     * and marks that interface as restarting. Deliberately
     * does *not* call @ref enqueueReset — graceful restart's entire purpose
     * is to preserve existing neighbor adjacencies and LSDB state across the
     * restart, not to tear them down.
     *
     * @param gracePeriodSeconds Grace period advertised to neighbors.
     * @param reason Restart reason advertised in the Grace-LSA.
     */
    void beginGracefulRestart(uint32_t gracePeriodSeconds, GraceRestartReason reason);

    /**
     * @brief Ends graceful restart on every owned interface.
     *
     * Flushes each interface's Grace-LSA and clears the in-progress flag.
     */
    void endGracefulRestart();

    /**
     * @brief Schedules a neighbor-configuration sync on the process queue.
     *
     * Config-change entry point: re-applies static `neighbor` configuration
     * across all OSPF interfaces.
     */
    void enqueueSyncNeighbor();

    /**
     * @brief Schedules an interface-list refresh on the process queue.
     *
     * Config-change entry point: re-evaluates which VRF interfaces should be
     * running OSPF (e.g. after `network` statements change).
     */
    void enqueueSyncNetworks();

    /// @brief Runs an interface sync deferred while a config file was loading.
    void flushConfigSyncs();

    /**
     * @brief Schedules a `passive-interface` change on the process queue.
     *
     * @param key Hardware interface the command named; its OSPF interfaces stop or resume sending Hellos.
     */
    void enqueueSyncPassive(const ::interface::InterfaceKey& key);

    /**
     * @brief Checks the process's `passive-interface` list.
     *
     * @param key Hardware interface to look for.
     * @return True when the list names it.
     */
    bool isPassive(const ::interface::InterfaceKey& key) const;

    /**
     * @brief Schedules a `summary-address` configuration sync on the process queue.
     *
     * Config-change entry point: delegates to
     * `ExternalOriginator::syncSummaryConfig()` on the scheduler thread.
     */
    void enqueueSyncSummaries();

    bool isASBR() const; ///< Returns true if this process is currently acting as an ASBR.
    bool isABR() const;  ///< Returns true if this process is currently acting as an ABR.
    uint32_t getRouterId() const; ///< The configured `router-id` if set, otherwise the one @ref calculateRID stored.

    InterfaceManager& getIfaceMgr() { return ifaceMgr; } ///< Accessor for config appliers (e.g. InterfaceRegistry) that live outside routing::ospf.

    /**
     * @brief Entry point for a received OSPF packet, delivered by the VRF.
     *
     * Called from the hardware RX path, which sits outside the OSPF subsystem
     * tree and must not reach into `OspfInterfaceBase`/`PacketDispatcher` directly
     * or touch neighbor/LSDB state itself. Posts the actual handling onto this
     * process's own scheduler so state is only ever touched from its control
     * thread. A no-op if this process has no interface matching
     * `(ospfIfaceId, areaId)` - OSPF carries no process ID on the wire, so the
     * VRF offers the packet to every process and at most one claims it.
     *
     * @param ospfIfaceId  `OspfInterfaceId::interfaceId` to match: the interface's
     *                     primary IPv4 address for classic OSPFv2, or its hardware
     *                     `InterfaceKey::getId()` for OSPFv3 (see
     *                     `InterfaceManager::refreshInterfaceList`, which builds the
     *                     same key the same way when it discovers an interface).
     * @param areaId       Area ID carried in the OSPF common header.
     * @param packetCopy   This process's own copy of the packet region from the start
     *                     of the IP payload through the end of the OSPF packet - the
     *                     original RX buffer is transient and reused as soon as the
     *                     caller returns.
     * @param ospfOffset   Byte offset of the OSPF header within @p packetCopy.
     * @param trailSize    Size of the payload following the fixed OSPF header.
     * @param neighborIp   Source IP address the packet arrived from, network-order
     *                     bytes (first 4 valid for OSPFv2/IPv4, all 16 for OSPFv3/IPv6).
     * @param multicast    True if the packet was sent to an OSPF multicast group.
     */
    void handleIncomingPacket(uint32_t ospfIfaceId, uint32_t areaId,
                               std::vector<uint8_t> packetCopy,
                               size_t ospfOffset, size_t trailSize,
                               std::array<uint8_t, 16> neighborIp, bool multicast);

    const bool isV3; ///< True when this process uses OSPFv3 packet encoding (RFC 5340).
    const bool afCapable = false;
    const uint16_t procId; ///< Process identifier; immutable after construction.
    const types::AddressFamily af; ///< Address family this process services.
    [[= ::show::Statistic{}]] ::show::ospf::Ospf stat; ///< What `show ip ospf` reads; built with the object, ahead of anything that publishes into it.
    core::VirtualRouter& routingInstance; ///< Owning VRF; used to query interface and RIB state.

private:
    friend class Area;
    friend class OspfRib;
    friend class InterfaceManager;
    friend class OspfInterfaceBase;
    friend class OspfInterface;
    friend class VirtualLink;
    friend class InterOriginator;
    friend class ExternalOriginator;
    friend struct RouteManagerUtility;

    /**
     * @brief Derives the automatic Router ID from the VRF's interface addresses and stores it.
     *
     * Takes the highest primary IPv4 address of an up loopback, else of any up interface; stores 0 when there is none. A
     * configured `router-id` is not read here: @ref getRouterId prefers it over this value. Called by the constructor, and
     * again by InterfaceManager::refreshInterfaceList while the process has no Router ID.
     *
     * @return True if an address was found.
     */
    bool calculateRID();

    // AREAS

    /**
     * @brief Looks up an area by its 32-bit area ID.
     *
     * @param areaId OSPF area identifier in host byte order.
     * @return Pointer to the @ref Area, or nullptr if not found.
     */
    Area* getArea(uint32_t areaId);

    /**
     * @brief Looks up an area origin context by its 32-bit area ID.
     *
     * @param areaId OSPF area identifier in host byte order.
     * @return Pointer to the @ref OriginatorContext, or nullptr if not found.
     */
    OriginatorContext* getOriginCtx(uint32_t areaId);

    /**
     * @brief Returns an existing area or creates a new one if it does not exist.
     *
     * @param areaId OSPF area identifier in host byte order.
     * @return Reference to the (possibly newly created) @ref Area.
     */
    Area& insureArea(uint32_t areaId);

    /**
     * @brief Removes an area and recalculates ABR status.
     *
     * Erases the area from the process map and re-evaluates whether this router
     * is still an ABR. Called automatically when the last interface in a
     * non-backbone area is removed.
     *
     * @param areaId OSPF area identifier to remove.
     */
    void removeArea(uint32_t areaId);

    /**
     * @brief Returns the number of areas currently configured on this process.
     */
    size_t areaSize() const;

    /**
     * @brief Invokes `fn(areaId, originContext)` for every area on this process.
     *
     * Lets the process-scoped originators reach each area's
     * @ref OriginatorContext without exposing the area map itself.
     *
     * @param fn Called once per area.
     */
    template <typename Fn>
    void forEachOriginCtx(Fn&& fn);

    /**
     * @brief Const overload of @ref forEachOriginCtx.
     */
    template <typename Fn>
    void forEachOriginCtx(Fn&& fn) const;

    /**
     * @brief Invokes `fn(areaId, area)` for every area on this process.
     *
     * Lets `InterfaceManager` enumerate each area's `virtual-link`
     * configuration list without exposing the area map itself.
     *
     * @param fn Called once per area.
     */
    template <typename Fn>
    void forEachArea(Fn&& fn);

    // ROUTER TYPE FLAGS

    /**
     * @brief Sets or clears the ASBR (Autonomous System Boundary Router) flag.
     *
     * A change fully refreshes every area's originated LSAs.
     *
     * @param val True to mark this router as an ASBR.
     */
    void setASBR(bool val);

    /**
     * @brief Sets or clears the ABR (Area Border Router) flag.
     *
     * A change re-syncs every area's range suppression.
     *
     * @param val True to mark this router as an ABR.
     */
    void setABR(bool val);

    OspfRib rib; ///< SPF-computed routes awaiting installation into the global RIB.
    TopologyTable table; ///< Process-wide topology table used for SPF and route computation.
    core::ProcessQueue scheduler; ///< Serialization queue for all LSA/SPF/origination work.
    std::atomic<bool> pendingConfigSync{false}; ///< An interface sync deferred until the config file finishes.

    InterOriginator interOriginator;       ///< ABR role: inter-area summary / ASBR-reachability origination.
    ExternalOriginator externalOriginator; ///< ASBR role: external LSA origination; owns the process-wide external LSDB.

    InterRouteManager interRouteManager;       ///< Derives inter-area routes from Type-3/Type-4 LSAs.
    ExternalRouteManager externalRouteManager; ///< Derives external routes from the process-wide external LSDB.

    InterfaceManager ifaceMgr; ///< Manages all OSPF-enabled interfaces in the owning VRF.

    // CONFIGS
    const config::OspfRegistry& configs; ///< Process-level OSPF configuration reference.
private:
    /**
     * @brief State hidden even from this class's friends.
     *
     * `OspfProcess` grants friendship to many internal collaborators; members
     * that no collaborator should touch directly (the area map, role flags,
     * event-subscription handles) live here, where only `OspfProcess` itself
     * has access.
     */
    struct Private
    {
    private:
        friend class OspfProcess;

        Private(OspfProcess& process);

        OspfProcess& process;

        // AREAS
        std::unordered_map<uint32_t, Area> areas; ///< All OSPF areas for this process, keyed by area ID.

        // ROUTER ROLE FLAGS
        bool abr = false;  ///< True when this router is an ABR (connects backbone to non-backbone area).
        bool asbr = false; ///< True when this router is an ASBR (redistributes external routes).
        std::atomic<uint32_t> rid;      ///< Elected or configured Router ID (host byte order).

        // INTERFACE EVENT SUBSCRIPTIONS
        uint32_t ifUpId, ifDownId, ipReadyId, ipDelId; ///< Event subscription handles; used to deregister on destruction.
    } priv;
};

template <typename Fn>
void OspfProcess::forEachOriginCtx(Fn&& fn)
{
    for (auto& [id, area] : priv.areas)
        fn(id, area.originContext);
}

template <typename Fn>
void OspfProcess::forEachArea(Fn&& fn)
{
    for (auto& [id, area] : priv.areas)
        fn(id, area);
}

template <typename Fn>
void OspfProcess::forEachOriginCtx(Fn&& fn) const
{
    for (const auto& [id, area] : priv.areas)
        fn(id, area.originContext);
}

inline Ospfv3Instance::~Ospfv3Instance()
{
    if (ipv4) delete ipv4;
    if (ipv6) delete ipv6;
}
} // namespace routing::ospf

#endif // OSPF_H

