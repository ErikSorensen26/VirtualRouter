/**
 * @file Global.h
 * @brief Central system controller owning all global router subsystems.
 */

/**
 * @defgroup CORE Core System
 * @brief Core router infrastructure: lifecycle management, scheduling, RIB/FIB, and global state.
 */

#ifndef GLOBAL_H
#define GLOBAL_H

#include <string>
#include <mutex>
#include <shared_mutex>
#include <atomic>
#include <ThreadPool.hpp>
#include <TimeManager.h>
#include <Mac.h>

#include "interface/configs/InterfaceType.hpp"
#include "qos/egress/TxQueueManager.h"
#include "qos/ingress/RxQueueManager.h"
#include "hardware/HardwareManager.h"
#include "utils/FileSystem.hpp"
#include "core/StartupFiles.hpp"
#include "security/keys/KeyChainManager.h"
#include "ControlScheduler.h"
#include "AddressFamily.hpp"
#include "registry/show/Statistic.hpp"
#include "registry/show/global/VersionShow.h"

#define DEFAULT_HOSTNAME "router"
#define DEFAULT_VRF ""

namespace config { class GlobalRegistry; struct VrfRegistry; struct InterfaceRegistry; struct BgpRegistry; }
namespace routing::bgp { class BgpProcess; }

namespace interface { class Interface; }
namespace show { class Formats; }
namespace hardware { struct HwIfaceInfo; }
namespace cli { class CliEngine; }
namespace cli::tree { class CommandTree; }
namespace services::dhcp { class DhcpServer; class Dhcpv6Server; }

/**
 * @namespace core
 * @brief Top-level namespace for all VirtualRouter core infrastructure.
 *
 * Contains the primary ownership and lifecycle objects: @ref Global (system
 * controller), @ref VirtualRouter (per-VRF routing instance), @ref RoutingTable
 * (RIB/FIB), @ref ControlScheduler (task scheduling), @ref ThreadPool, and
 * @ref TimeManager.  Nothing in this namespace handles packets directly; it
 * provides the scaffolding on which protocol subsystems are built.
 */
namespace core
{

class VirtualRouter;

/**
 * @struct GlobalProperties
 * @brief Construction-time options for @ref Global: filesystem, command tree, registry, and thread/queue sizing.
 * @ingroup CORE
 *
 * Passed once to @ref Global's constructor. A derived type, or a struct built with a custom @ref fileSystem or
 * pre-populated @ref registry, lets a caller substitute test doubles without changing @ref Global itself.
 *
 * @note Leaving @ref tree null disables both the CLI and the REST API, which drives its commands through
 * a non-interactive CliSession and so needs the same compiled tree.
 */
struct GlobalProperties
{
    GlobalProperties(utils::FileSystem& fs)
        : fileSystem(fs)
    {}

    // FileSystem
    utils::FileSystem& fileSystem;
    core::StartupFiles stfs;

    // Configs
    cli::tree::CommandTree* tree = nullptr;
    const show::Formats* formats = nullptr; ///< Compiled show formats; show actions render nothing without them.
    config::GlobalRegistry* registry = nullptr;

    // Threading
    size_t threadPoolCoreCount = 5;
    size_t threadPoolCapacity = (1 << 16);
    std::vector<int> txThreadPool = {0, 1, 2, 3};
    std::vector<int> rxThreadPool = {4, 5, 6, 7};
    double txQueueBias = 1.0;
    qos::egress::CpuPolicy txQueuePolicy = qos::egress::CpuPolicy::EqualShare;
    qos::ingress::CpuPolicy rxQueuePolicy = qos::ingress::CpuPolicy::EqualShare;

    bool txQdiscBypass = false;  ///< True bypasses the kernel qdisc layer on TX sockets; packets then will not appear in a capture tool.
    bool enableRouting = false;  ///< True enables packet routing; false is used by tests that only need config/CLI behavior.
    bool enableDummies = false;  ///< True allows dummy interfaces to be created dynamically.
    bool test = false;           ///< Set when constructing a Global for tests, as opposed to a real router process.
};

/**
 * @class Global
 * @brief Central control-plane and process-wide manager for all router subsystems.
 * @ingroup CORE
 *
 * This global class is the central routing engine for the system. It owns and manages
 * global services that must be accessible from other subsystems, including:
 *
 * - Global configuration state (AAA, IPv6 routing, NSF parameters, ARP/NDP settings)
 * - interface::Interface lifecycle management (creation, deletion, lookup)
 * - Virtual routing instances (VRFs)
 * - DHCPv4 / DHCPv6 server instances
 * - Thread pools and timing subsystem
 * - CLI engine (only when @ref GlobalProperties::tree is given)
 * - Hardware TX/RX queue managers
 * - Authentication key-chain infrastructure
 * - A single global BGP instance.
 *
 * ## Design Role
 * Global is the router process's system controller: the one object every subsystem that needs
 * cross-component state or coordination reaches through. It is never copied, never moved, and is
 * intended to remain alive for the entire lifetime of the application.
 *
 * All subsystems that require access to global state or cross-component coordination
 * interact with this class. This includes:
 *
 * - DHCP servers needing interface access
 * - Routing protocols resolving interfaces or VRFs
 * - CLI configuration commands altering system-wide behavior
 * - Hardware managers interacting with global thread pool resources
 * - ARP/NDP resolution layers referencing global neighbor limits and policy
 *
 * ## Concurrency Model
 * Global is multi-threaded by design, with fine-grained locking rather than one global lock:
 *
 * - Hostname protected by a std::shared_mutex
 * - interface::Interface list protected by a dedicated std::mutex
 * - Routing instance map protected by a dedicated std::mutex
 * - Atomic values for fast-path configuration flags (IPv6, AAA, NSF)
 * - utils::ThreadPool and core::TimeManager run protocol timers and async tasks
 *
 * ## Scope
 * Global owns lifecycle and configuration control; packet forwarding, protocol-specific logic (EIGRP, OSPF, BGP,
 * DHCP, NDP), and per-interface packet IO live in VirtualRouter, interface::Interface, and the protocol-specific
 * subsystems instead.
 *
 * Constructed once at program start and destroyed only at shutdown, at which point it releases every VirtualRouter
 * instance, interface::Interface object, and DHCPv4/DHCPv6 server it owns. No configuration or runtime state may
 * outlive it.
 */
class Global 
{
public:
    /**
     * @brief Constructs the system controller from @p props: thread pools, timing, queue managers, and (if a tree was given) the CLI engine.
     *
     * Allocates the thread pool and @ref core::TimeManager, configures the TX/RX queue managers per @p props's CPU
     * policy, and constructs the CLI engine when @ref GlobalProperties::tree is non-null -- passing this object to
     * it by reference, since the engine needs it during construction. Routing is enabled from the start only if
     * @ref GlobalProperties::enableRouting was set.
     *
     * @param props Construction-time options; see @ref GlobalProperties.
     */
    Global(GlobalProperties& props);

    /**
     * @brief Tears down every DHCPv4/DHCPv6 server, routing instance (VRF), and interface this Global owns.
     * @warning No subsystem may access this Global once teardown has begun.
     */
    ~Global();

    /// @brief Creates the global config registry, owned by this Global, unless one was already supplied.
    void initConfigs();

    // Hostname Management

    /**
     * @brief Set the system hostname.
     *
     * This operation is thread-safe and affects all subsystems displaying or using the
     * global hostname (CLI prompt, syslog, routing protocol identity in certain modes).
     *
     * @param name New hostname. Must be a valid CLI identifier.
     */
    void setHostname(const std::string& name);

    /**
     * @brief Retrieve the current system hostname.
     *
     * Lock-free for readers via shared lock. Used by CLI engine, syslog-like output,
     * DHCP servers, and various debugging messages.
     *
     * @return std::string Copy of current hostname.
     */
    std::string getHostname();

    // GLOBAL FEATURE FLAGS

    /**
     * @brief Enable or disable IPv6 unicast routing globally.
     *
     * Set by the `ipv6 unicast-routing` command. Routing protocols check this flag before installing IPv6 routes.
     *
     * @param enable True to enable, false to disable.
     */
    void setIPv6UnicastRouting(bool enable) { ipv6RoutingUnicast.store(enable, std::memory_order_relaxed); }

    /**
     * @brief Query whether IPv6 unicast routing is enabled.
     */
    bool isIPv6UnicastRouting() { return ipv6RoutingUnicast.load(std::memory_order_relaxed); }

    /**
     * @brief Enable or disable AAA processing globally.
     *
     * AAA controls how the CLI engine authenticates users and may affect management
     * protocols or system access control.
     */
    void setAAA(bool enable) { aaaEnabled.store(enable, std::memory_order_relaxed); }

    /**
     * @brief Determine if AAA is enabled.
     */
    bool isAAA() {return aaaEnabled.load(std::memory_order_relaxed); }

    /**
     * @brief Enable or disable PACKET_QDISC_BYPASS on TX sockets, process-wide.
     *
     * Trades away visibility to capture tools (tcpdump/Wireshark) for lower egress
     * overhead -- see TxQueueOpts::qdiscBypass. Recreates every interface's TX queues
     * so the change takes effect on already-up interfaces, not just new ones.
     *
     * @param enable True to bypass the qdisc layer (faster, invisible to captures).
     */
    void setTxQdiscBypass(bool enable) { txManager.setQdiscBypass(enable); }

    // INTERFACE MANAGEMENT

    /**
     * @brief Constructs the Interface for an already-created INTERFACE
     *        registry slot and inserts it into `interfaceList`.
     *
     * Called by the INTERFACE applier once the Executor (or startup-config
     * load) has created the registry slot.
     *
     * @param key Interface lookup key; must not already have a live instance.
     * @param cfg Registry slot to bind the new Interface to.
     * @return Pointer to the newly-constructed Interface, or nullptr on failure.
     */
    interface::Interface* addInterface(interface::InterfaceKey key, config::InterfaceRegistry& cfg);

    /**
     * @brief Retrieve an interface by its computed key.
     *
     * @param key Internal interface lookup key.
     * @return Pointer to interface::Interface or nullptr if not found.
     *
     * @note This returns a raw pointer; ownership stays with Global.
     */
    interface::Interface* getInterface(interface::InterfaceKey key);

    /**
     * @brief Erases the Interface for an INTERFACE key already removed
     *        from the registry.
     *
     * Called by the INTERFACE applier once the registry slot is gone.
     *
     * @param key Lookup key for the interface.
     * @return True if an interface was erased, false if not found.
     */
    bool removeInterface(interface::InterfaceKey key);

    // ROUTING INSTANCES (VRFs)

    /**
     * @brief Constructs the VirtualRouter for an already-created VRF_CONFIGS
     *        registry slot and inserts it into `routingInstances`.
     *
     * Called by the VRF_CONFIGS applier once the Executor (or startup-config
     * load) has created the registry slot.
     *
     * @param name Unique VRF name; must not already have a live instance.
     * @param cfg  Registry slot to bind the new VirtualRouter to.
     * @return Pointer to the newly-constructed VirtualRouter.
     */
    VirtualRouter* addRoutingInstance(const std::string& name, config::VrfRegistry& cfg);

    /**
     * @brief Retrieve a routing instance by name and optionally by address family.
     *
     * @param name VRF name.
     * @param ad Address family (IPv4/IPv6). If NONE, any AF is accepted.
     * @return Pointer to VirtualRouter or nullptr if not found or AF not enabled.
     */
    VirtualRouter* getRoutingInstance(const std::string& name = DEFAULT_VRF, types::AddressFamily ad = types::AddressFamily::NONE);

    /// @brief Calls @p fn on every VRF; the VRF table is not locked while @p fn runs.
    template <typename Fn>
    void forEachRoutingInstance(const Fn&& fn);

    /**
     * @brief Erases the VirtualRouter for a VRF_CONFIGS key already removed
     *        from the registry.
     *
     * Called by the VRF_CONFIGS applier once the registry slot is gone.
     *
     * @param name VRF name whose runtime instance should be torn down.
     * @return True if an instance was found and erased.
     */
    bool removeRoutingInstance(const std::string& name);

    // BGP PROCESSES

    /**
     * @brief Creates and registers a BGP process for autonomous system @p as.
     *
     * A BGP process is per-AS and spans every VRF -- it owns the AS-wide
     * AttributeManager flyweight store and peer-template table, and lazily
     * creates a per-VRF BgpScope the first time that VRF gets an address
     * family configured under this process.
     *
     * @param reg Registry to bind the new process to.
     * @param as  BGP autonomous system number.
     * @return Reference to the newly created process.
     */
    routing::bgp::BgpProcess* addBgp(config::BgpRegistry& reg, uint32_t as);

    /**
     * @brief The registered BGP process, if any.
     *
     * @return Pointer to the process, or `nullptr` if none is registered. There is at most one, despite @ref addBgp
     *         and @ref removeBgp taking an AS number.
     */
    routing::bgp::BgpProcess* getBgp();

    /**
     * @brief Tears down and unregisters the BGP process.
     * @param as BGP autonomous system number.
     * @return `true` if a matching process was found and removed.
     */
    bool removeBgp(uint32_t as);

    /**
     * @brief Tears down every EIGRP process of autonomous system @p as, in every VRF and both address families.
     *
     * Called when the `router eigrp` entry for @p as is removed, while its registry still exists: the processes hold
     * references into that registry and must be gone before it is.
     *
     * @param as EIGRP autonomous system number.
     */
    void removeEigrp(uint16_t as);

    // DHCP

    /// @brief The DHCPv4 server; null while none has been created.
    services::dhcp::DhcpServer* getDhcpServer();

    /// @brief The DHCPv6 server; null while none has been created.
    services::dhcp::Dhcpv6Server* getDhcpv6Server();

    utils::FileSystem& fileSystem;       ///< Filesystem backend, retained from GlobalProperties.
    core::StartupFiles stfs;            ///< Startup/config file paths, retained for the same reason.
    const show::Formats* formats;       ///< Compiled show formats, retained from GlobalProperties; may be null.

    core::ThreadPool threadPool;       ///< Global thread pool for off-loading.
    core::TimeManager timeManager;     ///< Global time manager for time keeping.
    ControlScheduler scheduler;        ///< Global control plane execution engine.

    // AUTHENTICATION

    security::authentication::KeyChainManager keyChainManager; ///< Manages key chains for protocols.

    // GLOBAL RESET

    /**
     * @brief Reset the entire global state to factory defaults.
     *
     * - Clears all interfaces
     * - Clears all routing instances except "default"
     * - Disables IPv6 routing
     * - Disables AAA
     * - Resets hostname to default
     *
     * @note All protocols and timers referencing removed interfaces or VRFs must be
     * prepared to handle invalidation after a reset.
     */
    void reset();

private:
    // INTERNAL STATE

    Global& operator=(const Global&) = delete;

    std::string hostname = DEFAULT_HOSTNAME;    ///< System hostname.
    std::shared_mutex hostnameMutex;            ///< Mutex protecting the hostname.

    std::atomic<bool> ipv6RoutingUnicast = false; ///< Global IPv6 routing flag.
    std::atomic<bool> aaaEnabled = false;         ///< Global AAA enable flag.

    // interface::Interface table
    std::mutex interfaceMutex; ///< Guards interfaceList for all CRUD operations.
    std::unordered_map<interface::InterfaceKey, interface::Interface> interfaceList; ///< All physical/logical interfaces. Owned by Global.

    // Routing Instances
    std::mutex routingInstanceMutex; ///< Guards routingInstances for all CRUD operations.
    std::unordered_map<std::string, VirtualRouter> routingInstances; ///< All VRF instances. Owned by Global.

    // BGP Processes
    routing::bgp::BgpProcess* bgpProcess = nullptr; ///< The single registered BGP process, if any; owned by Global.

    // DHCP SERVERS
    services::dhcp::DhcpServer* dhcpServer = nullptr;     ///< Global IPv4 DHCP Server.
    services::dhcp::Dhcpv6Server* dhcpv6Server = nullptr; ///< Global IPv6 DHCP Server.

    config::GlobalRegistry* configs = nullptr; ///< Heap-allocated global config registry (decouples Global.h from GlobalRegistry.h).
    bool configOwner = false; ///< Indicates whether this instance owns the configuration state.

public:
    // PUBLIC SYSTEM COMPONENTS

    bool routingEnabled = false; ///< Initial routing enable flag.
    bool testingMode = false;    ///< Testing mode flag.

    [[= ::show::Statistic{}]] ::show::version::Stat stat; ///< What `show version` reads; built with the object.

    config::GlobalRegistry& getConfigs(); ///< Returns the global configuration registry.

    /**
     * @brief Applies the startup configuration, executing each command within
     *        the global executor (a config-loading session bound to the global
     *        registry). No-op when no CLI engine is present.
     *
     * Call after construction and before any interactive session is created,
     * so sessions bind their context to an already-loaded global config.
     */
    void loadStartupConfig();

    utils::FileSystem& getFileSystem() { return fileSystem; } ///< Filesystem backend for config persistence.
    const core::StartupFiles& getStartupFiles() const { return stfs; } ///< Startup/config file paths.
    const show::Formats* getShowFormats() const { return formats; } ///< Compiled show formats, or null when none were given.

    cli::CliEngine* engine = nullptr;            ///< Global CLI engine for user interface.

    hardware::HardwareManager hwManager;       ///< Physical hardware manager.
    qos::egress::TxQueueManager txManager;      ///< Hardware TX queue controller.
    qos::ingress::RxQueueManager rxManager;     ///< Hardware RX queue controller.
};

template <typename Fn>
void Global::forEachRoutingInstance(const Fn&& fn)
{
    std::vector<VirtualRouter*> vrfs;
    {
        std::lock_guard<std::mutex> lock(routingInstanceMutex);
        vrfs.reserve(routingInstances.size());
        for (auto& [name, vrf] : routingInstances)
            vrfs.push_back(&vrf);
    }
    for (VirtualRouter* vrf : vrfs)
        fn(*vrf);
}
} // namespace core

#endif // GLOBAL_H

