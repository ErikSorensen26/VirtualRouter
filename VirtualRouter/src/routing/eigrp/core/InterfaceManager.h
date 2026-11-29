/**
 * @file InterfaceManager.h
 * @brief Manages the set of EIGRP-enabled interfaces for a single process.
 * @ingroup EIGRP_CORE
 */

#ifndef EIGRP_INTERFACE_MANAGER_H
#define EIGRP_INTERFACE_MANAGER_H

#include <cstdint>
#include <unordered_map>

#include "registry/config/RegistryContainer.hpp"

#include "interface/configs/InterfaceType.hpp"
namespace interface { class Interface; }
namespace types { struct IPAddress; }
namespace config { struct EigrpInterfaceRegistry; }

namespace routing::eigrp
{
class Eigrp;
class EigrpInterface;

/**
 * @brief Tracks and creates @ref EigrpInterface objects for a single EIGRP process.
 * @ingroup EIGRP_CORE
 *
 * `InterfaceManager` is the bridge between the system-level
 * @ref interface::Interface objects and the EIGRP-level @ref EigrpInterface
 * objects. The owning @ref Eigrp process subscribes to `IF_READY`/`IF_DOWN`
 * events on the per-VRF @ref interface::InterfaceManager; each event is handled as a single, targeted create or destroy for the
 * interface that fired it. The one sweep over every interface is in Eigrp::start.
 *
 * Owned by `Eigrp`. Does not perform packet I/O; that is the responsibility
 * of each `EigrpInterface`'s @ref ReliableTransport.
 *
 * ## Lifecycle & Ownership
 * `EigrpInterface` objects are stored by value in `eigrpInterfaceList`.
 * `deactivateAll()` must be called before destruction to cleanly tear down
 * neighbors and cancel timers.
 *
 * @warning Do not erase entries from `eigrpInterfaceList` while an interface's
 *          `ReliableTransport` or `InterfaceTimers` has an outstanding timer
 *          callback; the callback holds a reference to the `EigrpInterface`.
 */
class InterfaceManager
{
public:
    /**
     * @brief Constructs the manager bound to the given EIGRP process.
     *
     * @param process The @ref Eigrp process that owns this manager.
     */
    InterfaceManager(Eigrp& process);

    /**
     * @brief Destructs the manager.
     *
     * Callers must invoke `deactivateAll()` before destruction to ensure all
     * timer callbacks are cancelled.
     */
    ~InterfaceManager();

    /**
     * @brief Creates the @ref EigrpInterface for @p interface, if an AF_INTERFACE registry slot is configured for it.
     *
     * Called from the process's interface and address-ready event handlers and while it starts. No-op if the interface
     * already exists or has no slot; it never creates the slot.
     *
     * @param interface Physical interface to run EIGRP on.
     */
    void tryCreateInterface(interface::Interface& interface);

    /**
     * @brief Constructs the @ref EigrpInterface bound to an AF_INTERFACE registry slot and synchronizes its connected
     *        routes into the topology.
     *
     * @param key Interface lookup key.
     * @param cfg Registry slot to bind the new EigrpInterface to.
     * @return The new interface, or nullptr if it already exists, the physical interface is not in the VRF, or the
     *         process's address family is neither IPv4 nor IPv6.
     */
    EigrpInterface* createInterface(interface::InterfaceKey key, config::EigrpInterfaceRegistry& cfg);

    /**
     * @brief Detaches the registry slot from the EigrpInterface for @p key, then erases it. The slot may outlive it.
     *
     * @param key Lookup key for the interface.
     * @return True if an EigrpInterface was erased, false if not found.
     */
    bool destroyInterface(interface::InterfaceKey key);

    /**
     * @brief Brings down all active EIGRP interfaces, sending goodbye hellos
     *        and cancelling all timers.
     *
     * Called during process shutdown before the interface list is destroyed.
     */
    void deactivateAll();

    /**
     * @brief Looks up an @ref EigrpInterface by its interface key.
     *
     * @param key System interface identifier.
     * @return Pointer to the matching interface, or nullptr if not found.
     */
    EigrpInterface* getInterface(interface::InterfaceKey key);

    // INTERFACE LIST
    std::unordered_map<interface::InterfaceKey, EigrpInterface> eigrpInterfaceList; ///< Active EIGRP interfaces keyed by interface identifier.

private:
    /**
     * @brief Detaches the af-interface registry for @p key from the interface about to be destroyed.
     * @param key Lookup key for the interface; nothing happens when its registry slot is already gone.
     */
    void releaseRegistry(interface::InterfaceKey key);

    Eigrp& process; ///< Owning EIGRP process.
};
} // namespace routing::eigrp

#endif // EIGRP_INTERFACE_MANAGER_H

