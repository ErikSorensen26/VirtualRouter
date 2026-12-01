/**
 * @file InterfaceManager.h
 * @brief OSPF interface registry: creation, removal, and process-wide queries.
 * @ingroup OSPF_INTERFACE
 */

#ifndef OSPF_INTERFACE_MANAGER_H
#define OSPF_INTERFACE_MANAGER_H

#include <IPAddress.h>

#include "ospf/interface/InterfaceId.hpp"
#include "ospf/interface/OspfInterface.h"
#include "ospf/interface/VirtualLink.h"

namespace interface { class Interface; }
namespace types { struct IPAddress; }

namespace routing::ospf
{
class OspfProcess;
class Area;
class OspfInterfaceBase;
class OspfInterface;
struct FloodInfo;
struct LsaRecordRef;

/**
 * @brief Owns and indexes all OSPF interfaces active within one OSPF process.
 * @ingroup OSPF_INTERFACE
 *
 * `InterfaceManager` is the authoritative registry for `OspfInterfaceBase` objects
 * within an `OspfProcess`. It maps the composite `OspfInterfaceId` key (an interface id, which is the primary IPv4 address
 * for OSPFv2 and the hardware interface key for OSPFv3, plus the area) to the corresponding `OspfInterfaceBase` and provides the query
 * helpers that the SPF engine, flooding logic, and packet dispatcher use to
 * locate interfaces by address or area reachability.
 *
 * ## Architectural Role
 * `InterfaceManager` sits between the `OspfProcess` (which drives configuration
 * changes) and the individual `OspfInterfaceBase` objects (which run the per-link
 * protocol state). It does not own protocol logic itself; it is purely a
 * lifecycle and lookup layer.
 *
 * ## Lifecycle & Ownership
 * Constructed and owned by `OspfProcess`. `createInterface` inserts a new
 * `OspfInterfaceBase` into `ospfInterfaceList` in-place; `removeInterface` erases
 * and destroys it. `deactivateAll` destroys every interface and virtual link; ~OspfProcess calls
 * it. The destructor itself does nothing beyond destroying the maps.
 *
 * @warning `removeInterface` must not be called from within a callback that
 * holds a pointer to the interface being removed — doing so invalidates the
 * pointer mid-flight.
 *
 * @see OspfInterfaceBase
 * @see OspfProcess
 */
class InterfaceManager
{
public:
    /**
     * @brief Constructs the manager and associates it with an OSPF process.
     *
     * No interfaces are created at construction time; they are added
     * incrementally via `createInterface`.
     *
     * @param process  The owning OSPF process.
     */
    explicit InterfaceManager(OspfProcess& process);

    /**
     * @brief Destroys the manager and whatever interfaces and virtual links are still in its maps.
     */
    ~InterfaceManager();

    /**
     * @brief The interface for @p id, created for the given hardware interface if it does not exist.
     *
     * A new one gets its show row and originates its LSAs.
     *
     * @param interface  The hardware interface to run OSPF on.
     * @param id         Composite key (interface id + area).
     * @return Reference to the new or existing interface.
     */
    OspfInterfaceBase& createInterface(interface::Interface& interface, const OspfInterfaceId& id);

    /**
     * @brief Constructs the @ref OspfInterface for an already-created OSPFV3
     *        registry slot and inserts it into `ospfInterfaceList`.
     *
     * Called by the OSPFV3 applier once the registry slot exists; not for use
     * as a general entry point -- `addInterface()` is that entry point.
     *
     * @param interface Physical interface this OSPFv3 slot belongs to.
     * @param id        Composite key (hardware index + area) for this interface.
     * @param cfg       Registry slot to bind the new OspfInterface to.
     * @return Reference to the new interface, or to the existing one for @p id.
     */
    OspfInterfaceBase& createInterface(interface::Interface& interface, const OspfInterfaceId& id, const config::OspfGlobalInterfaceRegistry& cfg);

    /**
     * @brief Creates the OSPFV3 registry slot for a physical interface (OSPFv3 only).
     *
     * Called when the owning @ref OspfProcess observes `IF_READY` /
     * `IPV6_LL_READY` for `interface`. Unlike OSPFv2 (where area membership
     * is derived from `network` statements and requires `refreshInterfaceList()`),
     * OSPFv3 interfaces are enabled directly on the physical interface, so this
     * is a single targeted `emplaceBack()` -- no sweep. Firing it synchronously
     * invokes the OSPFV3 applier (InterfaceRegistry.cpp), which calls back into
     * `createInterface(interface, id, cfg)` for each OSPFv3 process (v4/v6)
     * registered under this process ID.
     *
     * No-op if this interface is already tracked for this process.
     *
     * @param interface Physical interface to enable OSPFv3 on; must not be null.
     */
    void addInterface(interface::Interface& interface);

    /**
     * @brief Removes the OSPFV3 registry slot for a physical interface (OSPFv3 only).
     *
     * Called when the owning @ref OspfProcess observes `IF_DOWN` /
     * `IPV6_LL_DEL` for `interface`. Firing `erase()` synchronously invokes
     * the OSPFV3 applier, which calls back into `removeInterface(id)`.
     *
     * No-op if no entry for this interface exists.
     *
     * @param interface Physical interface to disable OSPFv3 on.
     */
    void removeInterface(interface::Interface& interface);

    /**
     * @brief Removes and destroys the interface identified by @p id; a non-backbone area left without interfaces is
     *        removed too.
     *
     * @param id  Key of the interface to remove.
     */
    void removeInterface(const OspfInterfaceId& id);

    /**
     * @brief Removes every OSPF interface that belongs to a hardware interface.
     *
     * An interface may be attached to different areas by different address
     * families, so removal cannot assume area 0. All matching entries are
     * torn down through @ref removeInterface.
     *
     * @param hardwareId Encoded `InterfaceKey` of the physical interface.
     */
    void removeInterfacesFor(uint32_t hardwareId);

    /**
     * @brief Starts or stops Hellos on a hardware interface's OSPF interfaces, in every area.
     *
     * @param key Hardware interface whose passive state may have changed.
     */
    void syncPassive(const ::interface::InterfaceKey& key);

    /**
     * @brief Puts a hardware interface in the area its OSPFv3 address-family config names, leaving any other area.
     *
     * An interface with no configured area goes in area 0.
     *
     * @param interface Hardware interface to attach.
     * @param reg       The interface's `ospfv3 <process>` registry.
     */
    void attachOspfv3(interface::Interface& interface, config::OspfInterfaceAfRegistry& reg);

    /**
     * @brief Attaches every configured OSPFv3 interface; a no-op for OSPFv2.
     *
     * Run once a config file has been applied: attaching while it loads could put an interface in area 0
     * before its `area N` line is read, leaking its prefixes into the backbone as intra-area LSAs.
     */
    void syncOspfV3Interfaces();

    /**
     * @brief Reconciles the interface list against current system state.
     *
     * Adds interfaces that are now OSPF-enabled but not yet tracked, and
     * removes interfaces that have been de-configured. Called after bulk
     * configuration changes.
     */
    void refreshInterfaceList();

    /**
     * @brief Reconciles `virtualLinkList` against every area's `virtual-link` configuration.
     *
     * Creates a `VirtualLink` for each `(transit area, remote router-id)` pair
     * newly configured and destroys any no longer present. Called at the end
     * of `refreshInterfaceList()`, since virtual-link transmit resolution
     * depends on the same interface/area state that triggers it.
     */
    void syncVirtualLinks();

    /**
     * @brief Destroys every interface and virtual link.
     */
    void deactivateAll();

    /**
     * @brief Synchronises unicast neighbor configurations across all interfaces.
     *
     * Re-reads the unicast neighbor list from config for each interface and
     * reconciles it against the live neighbor table. Called after a global
     * neighbor configuration change.
     */
    void syncNeighbors();

    /**
     * @brief Tears down and restarts the adjacencies on one area's interfaces and virtual links.
     *
     * Each neighbor drops to Down and is rediscovered via the normal Hello exchange. Called by an area reset so no
     * adjacency state survives its LSDB flush.
     *
     * @param areaId Area whose adjacencies are reset.
     */
    void resetNeighbors(uint32_t areaId);

    /**
     * @brief Checks whether a managed interface with a given id belongs to an area; its state is not checked.
     *
     * @param area  OSPF area ID.
     * @param id    Interface id to look for.
     * @return True if one exists in @p area.
     */
    bool isInterfaceReachable(uint32_t area, uint32_t id);

    // GETTERS

    /**
     * @brief Looks up a const OSPF interface by its composite key.
     *
     * @param id  The interface key to search for.
     * @return Pointer to the `OspfInterfaceBase`, or `nullptr` if not found.
     */
    const OspfInterfaceBase* getInterface(const OspfInterfaceId& id) const;

    /**
     * @brief Looks up a const OSPF interface by one of its IP addresses.
     *
     * Searches the tracked interfaces, virtual links excluded, for
     * one whose OSPF interface address matches @p addr.
     *
     * @param addr  IP address to search for.
     * @return Pointer to the matching `OspfInterfaceBase`, or `nullptr`.
     */
    const OspfInterfaceBase* getInterfaceByAddress(const types::IPAddress& addr) const;

    /**
     * @brief Looks up a virtual link by its remote endpoint's router ID.
     *
     * `getInterface()` only searches hardware-bound interfaces
     * (`ospfInterfaceList`); virtual links are tracked separately in
     * `virtualLinkList` and are always keyed to area 0 (RFC 2328 SS15), so
     * this takes just the remote router ID rather than a full
     * `OspfInterfaceId`.
     *
     * @param remoteRid  Router ID of the virtual link's remote endpoint.
     * @return Pointer to the matching `VirtualLink`, or `nullptr` if none is configured.
     */
    const VirtualLink* getVirtualLink(uint32_t remoteRid) const;

    /**
     * @brief Finds the virtual link a received packet belongs to.
     *
     * @param interfaceId `OspfInterfaceId::interfaceId` of the interface the packet arrived on.
     * @param senderRid   Router ID in the packet's OSPF header.
     * @return The link to @p senderRid whose transit area that interface is in, or `nullptr`.
     */
    VirtualLink* findVirtualLink(uint32_t interfaceId, uint32_t senderRid);

    /**
     * @brief Returns the OSPF interface addresses of every managed interface in an area.
     *
     * Used by the SPF engine to enumerate intra-area transit links when
     * building the shortest-path tree.
     *
     * @param area  OSPF area ID to filter by.
     * @return The addresses of the interfaces in the area.
     */
    std::vector<types::IPAddress> getReachableInterfaces(uint32_t area);

    // INTERNAL GETTERS

    /**
     * @brief Returns an interface's global configuration registry.
     *
     * Access-mediation helper: `InterfaceManager` is a friend of
     * @ref OspfInterface, so OSPF-internal collaborators that are not can
     * read interface config through the manager instead of each being
     * friended individually.
     *
     * @param iface The interface whose base config is requested.
     * @return The interface's global configuration registry.
     */
    const config::OspfGlobalInterfaceRegistry& getGlobalInterfaceConfigs(const OspfInterface& iface) const;

    /**
     * @brief Returns an interface's version-specific (OSPFv2/OSPFv3) configuration registry.
     *
     * Same friend-mediation pattern as @ref getGlobalInterfaceConfigs.
     *
     * @param iface The interface whose config is requested.
     * @return The interface's version-specific configuration registry.
     */
    const config::OspfInterfaceBaseRegistry& getInterfaceConfigs(const OspfInterfaceBase& iface) const;

    /**
     * @brief Returns an interface's neighbor table for read-only inspection.
     *
     * Same friend-mediation pattern as @ref getInterfaceConfigs; used by
     * the route managers to resolve SPF next hops to neighbor addresses.
     *
     * @param iface The interface whose neighbor table is requested.
     * @return The interface's neighbor table.
     */
    const NeighborTable& getNTable(const OspfInterfaceBase& iface) const;

    // UPDATE

    /**
     * @brief Transmits a batch of flood-ready LSAs out of every eligible interface in an area.
     *
     * For each managed interface belonging to @p area (skipping those with
     * `database-filter all out` configured): on broadcast segments the batch
     * is sent once as a multicast reliable LS Update; on all other network types it is sent per-neighbor as unicast to neighbors
     * at Exchange or later. For the backbone it also goes to virtual-link neighbors.  Reliable delivery
     * (retransmission until acknowledged) is handled by each interface's
     * packet dispatcher.
     *
     * @param area    Area whose interfaces should flood the batch.
     * @param records Batch of (flood reason, LSA record reference) pairs.
     */
    void broadcastLsu(Area& area, std::vector<std::pair<FloodInfo, LsaRecordRef>>& records);

    // DEMAND CIRCUIT / FLOOD REDUCTION

    /**
     * @brief Applies an area-wide Demand-Circuit capability change to every DC-configured interface.
     *
     * Called by `Area::runDCIntegrityScan()` when the area's DC
     * compatibility flips.  For each interface configured for
     * `demand-circuit` or `flood-reduction` whose active state differs from
     * @p enabled: updates the flood-reduction flag, schedules a Hello so
     * neighbors learn the new DC bit, and re-originates the interface's
     * Router LSA contribution with the updated options.
     *
     * @param enabled True if every router in the area still supports DC
     *                operation (RFC 1793); false disables it everywhere.
     */
    void runDCIntegrityScan(bool enabled);

    // ITERATE

    /**
     * @brief Invokes `fn(id, interface)` for every managed interface.
     *
     * Iteration wrapper over the interface map so collaborators can walk all
     * interfaces without touching the container.  `fn` must not create or
     * remove interfaces during iteration.
     *
     * @param fn Callable given each interface's id and the interface; one returning bool stops the walk of the
     *        current list by returning true.
     */
    template <typename Fn>
    void forEach(Fn&& fn);

    /**
     * @brief Const overload of @ref forEach for read-only traversal.
     */
    template <typename Fn>
    void forEach(Fn&& fn) const;
    

private:

    std::unordered_map<OspfInterfaceId, OspfInterface> ospfInterfaceList;   ///< All OSPF interfaces keyed by (interfaceId, area).
    std::unordered_map<OspfInterfaceId, VirtualLink> virtualLinkList; ///< All OSPF virtual links keyed by (interfaceId, area).

    OspfProcess& process; ///< The owning OSPF process.
};

template <typename Fn>
void InterfaceManager::forEach(Fn&& fn)
{
    using ReturnType = std::invoke_result_t<decltype(fn), OspfInterfaceId, OspfInterfaceBase&>;
    for (auto& [id, iface] : ospfInterfaceList)
    {
        if constexpr (std::is_same_v<ReturnType, bool>)
        {
            if (fn(id, dynamic_cast<OspfInterfaceBase&>(iface)))
                break;
        }
        else
        {
            fn(id, dynamic_cast<OspfInterfaceBase&>(iface));
        }
    }
    for (auto& [id, link] : virtualLinkList)
    {
        if constexpr (std::is_same_v<ReturnType, bool>)
        {
            if (fn(id, dynamic_cast<OspfInterfaceBase&>(link)))
                break;
        }
        else
        {
            fn(id, dynamic_cast<OspfInterfaceBase&>(link));
        }
    }
}

template <typename Fn>
void InterfaceManager::forEach(Fn&& fn) const
{
    using ReturnType = std::invoke_result_t<decltype(fn), OspfInterfaceId, const OspfInterfaceBase&>;
    for (auto& [id, iface] : ospfInterfaceList)
    {
        if constexpr (std::is_same_v<ReturnType, bool>)
        {
            if (fn(id, dynamic_cast<const OspfInterfaceBase&>(iface)))
                break;
        }
        else
        {
            fn(id, dynamic_cast<const OspfInterfaceBase&>(iface));
        }
    }
    for (auto& [id, link] : virtualLinkList)
    {
        if constexpr (std::is_same_v<ReturnType, bool>)
        {
            if (fn(id, dynamic_cast<const OspfInterfaceBase&>(link)))
                break;
        }
        else
        {
            fn(id, dynamic_cast<const OspfInterfaceBase&>(link));
        }
    }
}
} // namespace routing::ospf

#endif // OSPF_INTERFACE_MANAGER_H
