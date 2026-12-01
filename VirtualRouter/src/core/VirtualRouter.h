/**
 * @file VirtualRouter.h
 * @brief Per-VRF routing instance owning protocols, RIB, and interface namespace.
 * @ingroup CORE
 */

/**
 * @defgroup ROUTING Routing Protocols
 * @brief All routing protocol implementations (EIGRP, OSPF, BGP, RIP).
 */

#ifndef VIRTUAL_ROUTER_H
#define VIRTUAL_ROUTER_H

#include <array>
#include <string>
#include <set>
#include <vector>
#include <AddressFamily.hpp>

#include "tcp/Tcp.h"
#include "routing/RoutingTable.h"
#include "interface/InterfaceManager.h"
#include "registry/show/data/Statistic.hpp"
#include "registry/show/stats/vrf/VrfShow.h"

namespace config { struct VrfRegistry; struct GlobalRegistry; struct EigrpRegistry; struct OspfRegistry; struct BgpRegistry; }
namespace interface { class Interface; enum class InterfaceType : uint8_t; }
namespace routing::eigrp { struct Eigrp; struct EigrpAutonomousSystem; }
namespace routing::ospf { class OspfProcess; struct Ospfv3Instance; }

namespace core
{

class Global;
class ControlScheduler;

/**
 * @brief Represents a complete routing instance (VRF) within the virtual router.
 * @ingroup CORE
 *
 * A VirtualRouter mirrors the behavior of a VRF (Virtual Routing and Forwarding instance).
 *
 * Each VirtualRouter instance contains:
 * - Independent RIB/FIB routing tables
 * - Independent TCP socket/connection tables
 * - Its own interface namespace (only interfaces explicitly added belong to this VRF)
 * - Independent enablement of IPv4 and IPv6 address families
 * - Independent instances of routing protocols (EIGRP, OSPFv2, OSPFv3)
 *
 * ## Architectural Role
 * VirtualRouter serves as the boundary between:
 * - The **global system controller** (`Global`) and
 * - **Per-VRF control-plane logic**, such as routing protocols.
 *
 * It isolates routing information so that multiple routing contexts can exist in parallel,
 * enabling realistic testing, protocol isolation, and multi-tenant logical topologies.
 *
 * The VRF owns all of its protocol process instances. They interact with `routingTable`
 * for RIB insertion/removal, with attached interfaces for neighbor discovery and hello
 * processing, and with Global configuration for timing and authentication policies.
 *
 * ## Lifecycle & Ownership
 * - Owned and created by the `Global` object.
 * - Interfaces are not owned by VirtualRouter; they are globally allocated (by `Global`)
 *   and merely *attached* to a VRF through `ifaceMgr`.
 * - EIGRP autonomous systems (`eigrpList`) and OSPFv2/v3 process instances (`ospfList`/`ospfv3List`),
 *   all held by value, are owned by the VirtualRouter.
 * - @ref stopRoutingProtocols tears down every owned protocol instance without touching
 *   attached interfaces or `ifaceMgr`; the destructor calls it and does nothing else --
 *   interface detachment from this VRF is the caller's responsibility beforehand
 *   (see `Global::removeInterface`/`Global::~Global`).
 *
 * @note This class has no mutex of its own; `ifaceMgr` guards its own interface map
 * internally, and every other member here is accessed only from the owning thread
 * or through the scheduler each protocol process serializes its own work on.
 */
class VirtualRouter
{
public:
    friend class EigrpTest; ///< Test harness access for controlled protocol testing.

    /**
     * @brief Constructs an empty VRF with no attached interfaces or protocol instances.
     *
     * IPv4 is enabled by default because it is the most common base AF.
     *
     * @param global Reference to the Global controller that owns this VRF.
     * @param name   Unique VRF name (e.g., "default").
     * @param cfg    Registry slot already created (by the Executor, via
     *               `emplaceBack`) for this VRF; VirtualRouter binds to it
     *               rather than creating its own.
     */
    VirtualRouter(Global& global, const std::string& name, config::VrfRegistry& cfg);

    /**
     * @brief Calls @ref stopRoutingProtocols; does not touch attached interfaces.
     *
     * Callers that also need interfaces removed from this VRF (`Global::reset()`,
     * `~Global()`) must do so themselves before or after destroying this object.
     */
    ~VirtualRouter();

    /**
     * @brief True when nothing is still referencing this VRF, so it can safely be deleted.
     */
    bool empty();

    /**
     * @brief Calculates a default Router ID: the highest primary IPv4 address of an up loopback, else of any up interface.
     *
     * @note Not reserved once calculated: if the address a Router ID was taken from still exists when another
     * process calculates its own, the two can collide. Set the Router ID explicitly on a process to avoid this.
     *
     * @param[out] rid Set to the calculated Router ID, or to 0 when there is none.
     * @return False when no up interface has an IPv4 address.
     */
    bool calculateRID(uint32_t& rid);

    /**
     * @brief Set of enabled address families (IPv4, IPv6).
     *
     * Global::getRoutingInstance filters on it
     * when asked for a family.
     */
    std::set<types::AddressFamily> enabledAddressFamilies;

    [[= ::show::Statistic{}]] ::show::vrf::Vrf stat; ///< What `show vrf` reads for this instance, through Global's stat.

    // EIGRP AUTONOMOUS SYSTEM

    /**
     * @brief The EIGRP classic autonomous system for address family @p af, created if it does not exist.
     * @param reg Registry a new process is bound to.
     * @param id  Autonomous system number.
     * @param af  Address family (IPv4 or IPv6) this instance serves.
     * @return Reference to the process.
     * @throws std::runtime_error if @p af is neither IPv4 nor IPv6.
     */
    routing::eigrp::Eigrp& addEigrpAutonomousSystem(config::EigrpRegistry& reg, uint16_t id, types::AddressFamily af);

    /**
     * @brief Looks up an existing EIGRP classic autonomous system.
     * @param id Autonomous system number.
     * @param af Address family (IPv4 or IPv6) of the instance to find.
     * @return Pointer to the process, or `nullptr` if none is registered.
     */
    routing::eigrp::Eigrp* getEigrpAutonomousSystem(uint16_t id, types::AddressFamily af);

    /**
     * @brief Tears down and unregisters an EIGRP classic autonomous system.
     * @param id Autonomous system number.
     * @param af Address family (IPv4 or IPv6) of the instance to remove.
     * @return `true` if the AS has an entry and @p af is IPv4 or IPv6, even when that family had no process.
     */
    bool removeEigrpAutonomousSystem(uint16_t id, types::AddressFamily af);

    // OSPF PROCESS

    /**
     * @brief The OSPFv2 process @p id, created if it does not exist.
     * @param reg Registry a new process is bound to.
     * @param id  OSPF process ID.
     * @return Reference to the process.
     */
    routing::ospf::OspfProcess& addOspf(config::OspfRegistry& reg, uint16_t id);

    /**
     * @brief Looks up an existing OSPFv2 process.
     * @param id OSPF process ID.
     * @return Pointer to the process, or `nullptr` if none is registered.
     */
    routing::ospf::OspfProcess* getOspf(uint16_t id);

    /**
     * @brief Tears down and unregisters an OSPFv2 process.
     * @param id OSPF process ID.
     * @return `true` if a matching process was found and removed.
     */
    bool removeOspf(uint16_t id);

    // OSPFv3 PROCESS

    /**
     * @brief The OSPFv3 instance @p id, created with no processes if it does not exist.
     * @param id OSPF process ID.
     * @return Reference to the instance.
     */
    routing::ospf::Ospfv3Instance& getOspfv3Instance(uint16_t id);

    /**
     * @brief The OSPFv3 process for address family @p af, created if it does not exist.
     * @param reg Registry a new process is bound to.
     * @param id  OSPF process ID.
     * @param af  Address family (IPv4 or IPv6) this instance serves.
     * @return Reference to the process.
     * @throws std::runtime_error if @p af is neither IPv4 nor IPv6.
     */
    routing::ospf::OspfProcess& addOspfv3(config::OspfRegistry& reg, uint16_t id, types::AddressFamily af);

    /**
     * @brief Looks up an existing OSPFv3 process.
     * @param id OSPF process ID.
     * @param af Address family (IPv4 or IPv6) of the instance to find.
     * @return Pointer to the process, or `nullptr` if none is registered.
     */
    routing::ospf::OspfProcess* getOspfv3(uint16_t id, types::AddressFamily af);

    /**
     * @brief Tears down and unregisters an OSPFv3 process.
     *
     * An instance left with no processes is erased, except in the default VRF, whose instance `router ospfv3` binds.
     *
     * @param id OSPF process ID.
     * @param af Address family (IPv4 or IPv6) of the instance to remove.
     * @return `true` if the ID has an entry and @p af is IPv4 or IPv6, even when that family had no process.
     */
    bool removeOspfv3(uint16_t id, types::AddressFamily af);

    /**
     * @brief Gives a received OSPF packet to this VRF's processes of its version.
     *
     * OSPF carries no process ID, so each of them gets its own copy and drops one that matches none of its
     * interfaces. The parameters after @p isV3 are those of OspfProcess::handleIncomingPacket.
     *
     * @param isV3        True for an OSPFv3 packet.
     * @param ospfIfaceId OSPF interface ID of the interface it arrived on.
     * @param areaId      Area ID from the OSPF header.
     * @param packet      From the start of the IP payload through the end of the OSPF packet.
     * @param ospfOffset  Where the OSPF header starts in @p packet.
     * @param trailSize   Bytes following the fixed OSPF header.
     * @param neighborIp  Source address, network order.
     * @param multicast   True when sent to an OSPF multicast group.
     */
    void receiveOspfPacket(bool isV3, uint32_t ospfIfaceId, uint32_t areaId, const std::vector<uint8_t>& packet,
                           size_t ospfOffset, size_t trailSize, const std::array<uint8_t, 16>& neighborIp, bool multicast);

    /// @brief Has every OSPF process run the interface sync it deferred while a config file was being applied.
    void flushOspfConfigSyncs();

    /**
     * @brief Tears down every EIGRP AS, OSPFv2 process, and OSPFv3 instance on
     *        this VRF, without destroying the VRF itself.
     *
     * Destroying these process objects is what cancels and drains their
     * per-interface protocol timers (e.g. OSPF's Hello timer - see
     * `OspfInterfaceBase`/`InterfaceTimers`), which reach back into this VRF's
     * `interface::Interface` objects on cancellation. Callers that are about to
     * destroy interfaces and/or this VRF (Global::reset(), ~Global()) must call
     * this first and let it finish, so no protocol timer callback can still be
     * touching an Interface when it goes away. `~VirtualRouter()` also calls
     * this, so a bare `delete`/erase of a VirtualRouter remains safe on its own.
     */
    void stopRoutingProtocols();

    // GLOBAL HELPERS

    /**
     * @brief Returns the per-VRF interface manager.
     *
     * The @ref interface::InterfaceManager tracks which interfaces belong to this
     * VRF and exposes iteration and lookup over that set.
     *
     * @return The interface manager.
     */
    interface::InterfaceManager& getInterfaceManager() { return ifaceMgr; }

    /**
     * @brief Returns the per-VRF configuration registry.
     *
     * The @ref config::VrfRegistry holds all configs belonging to this VRF.
     *
     * @return The VRF registry.
     */
    config::VrfRegistry& getConfigs();

    /**
     * @brief Returns the global configuration registry.
     *
     * The @ref config::GlobalRegistry holds all configs belonging to the global scope.
     *
     * @return The global registry.
     */
    config::GlobalRegistry& getGlobalConfigs();

    std::string getName() { return instanceName; }
    uint32_t getInstanceId() { return instanceId; }
    bool isDefault() { return defaulted; }
    Global& getGlobal() { return global; }

    /**
     * @brief Returns the per-VRF Routing Information Base.
     *
     * Protocols install and withdraw routes here. The RIB in turn updates the
     * FIB and notifies any registered @ref RouteWatcher observers.
     *
     * @return The routing table.
     */
    RoutingTable& getRib() { return routingTable; }

    /// @brief Returns a const view of the per-VRF RIB for read-only consumers.
    const RoutingTable& getRib() const { return routingTable; }

    /**
     * @brief Returns the per-VRF TCP connection manager.
     *
     * Used by BGP and other TCP-based protocols to open and accept connections
     * scoped to this VRF's address space.
     *
     * @return The TCP stack.
     */
    transport::tcp::Tcp& getTcp() { return tcpManager; }

    /**
     * @brief Returns the global @ref ControlScheduler shared by all VRFs.
     *
     * Protocols use this to obtain @ref ProcessQueue instances for serialized,
     * timer-aware task scheduling.
     *
     * @return The shared scheduler.
     */
    ControlScheduler& getControlScheduler();
    
private:
    friend class interface::Interface;
    uint32_t instanceId{0};
    const bool defaulted{false}; ///< True for the single "default" VRF that cannot be deleted.

    config::VrfRegistry& configs; ///< Tracks all VRF related configs.

    interface::InterfaceManager ifaceMgr; ///< Tracks interfaces attached to this VRF.

    transport::tcp::Tcp tcpManager; ///< Per-VRF TCP stack for BGP and other transport protocols.

    std::unordered_map<uint32_t, routing::eigrp::EigrpAutonomousSystem> eigrpList; ///< Classic-mode EIGRP AS containers. Keyed by AS number.

    std::unordered_map<uint32_t, routing::ospf::OspfProcess> ospfList; ///< OSPFv2 process instances. Keyed by process ID.
    std::unordered_map<uint32_t, routing::ospf::Ospfv3Instance> ospfv3List; ///< OSPFv3 instances. Keyed by process ID.

    std::string instanceName; ///< Human-readable VRF identifier.

    RoutingTable routingTable; ///< Per-VRF Routing Table (RIB + FIB generation logic).
    Global& global; ///< Reference to global system controller.
};

} // namespace core

#endif // VIRTUAL_ROUTER_H

