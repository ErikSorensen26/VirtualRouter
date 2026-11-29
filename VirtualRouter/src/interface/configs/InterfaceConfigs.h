/**
 * @file InterfaceConfigs.h
 * @brief Per-interface address, MTU, and protocol configuration state.
 * @ingroup INTERFACE_CONFIGS
 */

/**
 * @defgroup INTERFACE_CONFIGS Interface Configs
 * @ingroup INTERFACE
 * @brief Per-interface address, MTU, type, and protocol configuration state.
 */

#ifndef INTERFACE_CONFIGS_H
#define INTERFACE_CONFIGS_H

#include <atomic>
#include <vector>
#include <unordered_set>
#include <cstring>
#include <unordered_set>
#include <IPAddress.h>
#include <Mac.h>
#include <optional>
#include <mutex>

#include "InterfaceType.hpp"

namespace core { class Global; class TimeManager; }
namespace hardware { struct HwIfaceInfo; }
namespace infrastructure { class Ndp; }
namespace services::dhcp { struct InterfaceConfigs; struct DhcpNetwork; struct Dhcpv6Network; }
namespace config { struct InterfaceRegistry; }
class Internal_NdpTest;

namespace interface
{
class MockInterface;
enum class InterfaceType : uint8_t;
class Interface;

// INTERFACE CONFIGS

/**
 * @brief Holds the address state and config-registry binding of a single interface.
 * @ingroup INTERFACE_CONFIGS
 *
 * Holds the interface identity and hardware descriptor, the IPv4 and IPv6 address assignments (with DAD state for
 * IPv6), the cached MAC and the DHCPv6 attachment; configurable parameters live in its
 * config::InterfaceRegistry. Aggregated inside `Interface`, which adds the behavior; protocol instances reach it via
 * `Interface::configs` and keep their own per-interface objects (e.g. `EigrpInterface`) referring back to it.
 *
 * Each of `IPv4State` and `IPv6State` has its own `std::mutex` for its address lists; there is no lock over both.
 *
 * @see Interface
 */
class InterfaceConfigs
{
public:
    /**
     * @brief Constructs interface configuration state from hardware metadata.
     *
     * Computes the @ref key from @p type and @p id, hands the IPv6 state the owning interface's timer service for DAD
     * and address-lifetime timers, and binds to a pre-built @ref config::InterfaceRegistry (created by the INTERFACE
     * applier, which calls Global::addInterface) rather than creating one via `emplaceBack`.
     *
     * @param iface Interface that owns this configuration state.
     * @param type  Logical interface type (Ethernet, Loopback, etc.).
     * @param id    Interface number; may include a fractional sub-interface component.
     * @param info  Hardware descriptor; must outlive this object.
     * @param cfg   Registry slot already created for this interface.
     */
    InterfaceConfigs(interface::Interface& iface, InterfaceType type, float id, const hardware::HwIfaceInfo& info, config::InterfaceRegistry& cfg);

    /**
     * @brief Destroys the interface configuration, cancelling any pending address timers.
     *
     * The @ref IPv6State destructor cancels the address lifetime timers
     * before releasing address storage; DAD timers belong to Ndp.
     */
    ~InterfaceConfigs();

    /**
     * @brief Returns true if the interface currently holds the given address and prefix.
     *
     * Checks the primary and secondary IPv4 addresses; when neither matches, the same pointer is read again as an
     * IPv6 address and checked against the IPv6 lists, so it must have 16 readable bytes.
     *
     * @param address  Network-order address bytes.
     * @param len      Prefix length in bits.
     * @return True if an address list holds it.
     */
    bool hasAddress(const uint8_t* address, uint8_t len);
    /**
     * @brief Returns true if the interface currently holds the given IPv6 address and prefix.
     *
     * @param address  128-bit IPv6 address in host byte order.
     * @param len      Prefix length in bits.
     * @return True if an IPv6 address list holds it.
     */
    bool hasAddress(__uint128_t address, uint8_t len);

    /**
     * @brief Writes the interface MAC address into @p mac and returns @p mac.
     *
     * @param mac  6-byte output buffer; must not be null.
     * @return Pointer to @p mac for convenience chaining.
     */
    uint8_t* getMac(uint8_t* mac);

    types::Mac getMac();

    // Getters

    /// @brief Returns the configured transmit bandwidth for this interface in kbps.
    uint32_t getBandwidth();

    /// @brief Returns the configured receive bandwidth for this interface in kbps.
    uint32_t getReceiveBandwidth();

    config::InterfaceRegistry& getConfigs() { return configs; }

    const config::InterfaceRegistry& getConfigs() const { return configs; }

    /**
     * @brief Re-reads the hardware MAC address and updates the cached atomic value.
     *
     * Called when the MAC changes (e.g. after a `mac-address` config command).
     * Writes to the `macAddress` atomic so the data plane picks up the new value
     * without a lock.
     */
    void syncMac();

    /**
     * @brief Re-reads the primary IPv4 address config and applies it.
     *
     * Called by the constructor and by the `IP_ADDRESS_DHCP` config applier (`InterfaceRegistry.cpp`). Not yet
     * implemented, so toggling DHCP on an interface currently has no effect.
     */
    void syncPrimaryIP();

    /**
     * @brief Re-reads the secondary IPv4 address config and applies it.
     *
     * Called by the constructor. Not yet implemented.
     */
    void syncSecondaryIP();

    /**
     * @brief Re-reads the IPv4 link-local address config and applies it.
     *
     * Called by the constructor. Not yet implemented.
     */
    void syncLocalLink();

    /**
     * @brief Re-reads the IPv6 address config and applies it.
     *
     * Called by the constructor. Not yet implemented.
     */
    void syncIPv6();

    /**
     * @brief Re-reads the DHCPv6 client/relay config and applies it.
     *
     * Called by the constructor. Not yet implemented.
     */
    void syncDhcpv6();

    float         id;            ///< Interface number, including sub-interface fraction.
    InterfaceType interfaceType; ///< Logical interface type.
    InterfaceKey  key;           ///< Composite key encoding type and id; used for global interface lookup.

    const hardware::HwIfaceInfo& hwInfo; ///< Immutable hardware descriptor; owned externally.

    // IPv4 STATE

    /**
     * @brief Holds the primary and secondary IPv4 address assignments for the interface.
     *
     * At most one primary address and any number of secondary addresses may be configured simultaneously. The secondary
     * list is serialized under `ipMutex`; the primary address and mask are two separate atomics, written and read without
     * it, so a reader can see one updated before the other.
     */
    struct IPv4State
    {
        IPv4State() : mask(0), address(0) {}

        std::atomic<uint16_t> mtu{1500};      ///< IPv4 MTU.
        std::atomic<bool>     mtuLocal{false}; ///< True if the IPv4 MTU was explicitly configured rather than inherited.

        /**
         * @brief Sets the primary IPv4 address, replacing any previous primary.
         * @ingroup INTERFACE_CONFIGS
         *
         * @param prefix  New primary address and prefix length.
         */
        void setPrimaryAddress(types::IPv4Prefix prefix);

        /**
         * @brief Adds a secondary IPv4 address.
         *
         * Secondary addresses are used when a single interface must serve
         * multiple subnets (e.g. router-on-a-stick configurations).
         *
         * @param prefix  Secondary address and prefix length to add.
         */
        void addSecondaryAddress(types::IPv4Prefix prefix);

        /// @brief Clears the primary IPv4 address, resetting address and mask atomics to zero.
        void removePrimaryAddress();

        /**
         * @brief Removes a specific secondary address.
         *
         * @param prefix  Address and prefix length to remove.
         */
        void removeSecondaryAddress(types::IPv4Prefix prefix);

        /**
         * @brief Removes all secondary addresses.
         */
        void clearSecondaryAddresses();

        /**
         * @brief Writes the primary IPv4 address into @p out and returns @p out.
         *
         * @param out  4-byte output buffer in network order.
         * @return Pointer to @p out.
         */
        uint8_t* getPrimaryAddress(uint8_t* out) const;

        /**
         * @brief Writes the first secondary IPv4 address into @p out and returns @p out.
         *
         * @param out  4-byte output buffer in network order.
         * @return Pointer to @p out, or nullptr if no secondary address is configured.
         */
        uint8_t* getSecondaryAddress(uint8_t* out) const;

        types::IPv4Address getPrimaryAddress() const;

        /// @brief Returns the first secondary IPv4 address, or `std::nullopt` if none is configured.
        std::optional<types::IPv4Address> getSecondaryAddress() const;

        bool hasPrimaryAddress() const;

        /// @brief Returns true if the primary address matches @p prefix exactly.
        bool hasPrimaryAddress(types::IPv4Prefix prefix) const;

        /// @brief Returns true if the primary address matches the given raw address and mask length.
        bool hasPrimaryAddress(const uint8_t* addr, uint8_t mask) const;

        /// @brief Returns true if any secondary address matches @p prefix exactly.
        bool hasSecondaryAddress(types::IPv4Prefix prefix) const;

        /// @brief Returns true if any secondary address matches the given raw address and mask length.
        bool hasSecondaryAddress(const uint8_t* addr, uint8_t mask) const;

        /**
         * @brief Writes the primary address into @p out and returns its prefix length.
         *
         * @param out  4-byte output buffer for the address, in network order.
         * @return The primary prefix length in bits.
         */
        uint8_t getPrimaryPrefix(uint8_t* out) const;

        /**
         * @brief Writes the first secondary address into @p out and returns its prefix length.
         *
         * @param out  4-byte output buffer for the address, in network order.
         * @return The prefix length if a secondary exists, otherwise `std::nullopt`.
         */
        std::optional<uint8_t> getSecondaryPrefix(uint8_t* out) const;

        /// @brief Returns the primary address as a prefix (address + length).
        types::IPv4Prefix getPrimaryPrefix(bool maintainAddress = false) const;

        /// @brief Returns the first secondary prefix, or `std::nullopt` if none is configured.
        std::optional<types::IPv4Prefix> getSecondaryPrefix(bool maintainAddress);

        uint8_t getPrimaryMask() const;

        /// @brief Returns the first secondary address prefix length, or `std::nullopt` if none is configured.
        std::optional<uint8_t> getSecondaryMask() const;

        /// @brief Returns a list of all secondary IPv4 addresses (without prefix lengths).
        std::vector<types::IPv4Address> getSecondaryList() const;

        /**
         * @brief Returns the list of secondary prefixes.
         *
         * @param maintainAddress  When true, each prefix retains the host bits of
         *                         the assigned address rather than being masked to
         *                         network address form.
         * @return The secondary prefixes.
         */
        std::vector<types::IPv4Prefix> getSecondaryPrefixList(bool maintainAddress = false) const;

        /// @brief Returns the set of all secondary IPv4 addresses (without prefix lengths).
        std::unordered_set<types::IPv4Address> getSecondarySet() const;

        /**
         * @brief Returns the set of secondary prefixes.
         *
         * @param maintainAddress  See @ref getSecondaryPrefixList.
         * @return The secondary prefixes as a set.
         */
        std::unordered_set<types::IPv4Prefix> getSecondaryPrefixSet(bool maintainAddress = false) const;

        /// @brief Returns true if the primary address matches the raw 4-byte network-order address @p ip.
        bool comparePrimaryAddress(const uint8_t* ip);

        /// @brief Returns true if the primary address matches @p ip.
        bool comparePrimaryAddress(types::IPv4Address ip);

        /// @brief Returns true if the primary address and prefix length both match @p prefix.
        bool comparePrimaryPrefix(types::IPv4Prefix prefix);

        /// @brief Returns true if a secondary address matches the raw 4-byte network-order address @p ip.
        bool compareSecondaryAddress(const uint8_t* ip);

        /// @brief Returns true if the secondary address matches @p ip.
        bool compareSecondaryAddress(types::IPv4Address ip);

        /// @brief Returns true if a secondary address and prefix length both match @p prefix.
        bool compareSecondaryAddress(types::IPv4Prefix prefix);

    private:
        mutable std::mutex ipMutex;          ///< Guards the secondary address list.
        std::atomic<uint8_t>  mask{0};       ///< Primary address prefix length in bits.
        std::atomic<uint32_t> address;       ///< Primary IPv4 address in host byte order.

        std::vector<types::IPv4Prefix> secondary; ///< Secondary IPv4 address/prefix list.

        friend class MockInterface;
        friend class Interface;
    } ipv4;

    // IPv6 STATE

    /**
     * @brief Holds all IPv6 address assignments and DAD state for the interface.
     *
     * Manages up to one link-local address, any number of global unicast
     * addresses, and any number of unique-local (ULA) addresses. Each address
     * tracks Duplicate Address Detection (DAD) state through `tentative` and
     * `valid` flags, and may have associated preferred/valid lifetime timers
     * managed by the @ref core::TimeManager reference.
     *
     * ## Concurrency Model
     * All address list mutations and reads that span more than one address field
     * are serialized under the internal `shared_mutex ipMutex`. The `mtu` and
     * `mtuLocal` atomics may be read without the lock.
     *
     * @see infrastructure::Ndp
     */
    struct IPv6State
    {
        friend class ::Internal_NdpTest;

        /**
         * @brief Constructs IPv6 state bound to @p tmgr for address lifetime management.
         * @ingroup INTERFACE_CONFIGS
         *
         * @param tmgr Timer service holding the preferred
         *              and valid lifetime timers, which this state cancels.
         */
        explicit IPv6State(core::TimeManager& tmgr);

        /**
         * @brief Destroys IPv6 state and cancels the address lifetime timers.
         */
        ~IPv6State();

        /**
         * @brief Tracks the state of a single IPv6 address assignment through DAD and lifetime stages.
         *
         * An address progresses from tentative → valid → deprecated as its
         * preferred lifetime expires. The `globalTentative` / `globalValid`
         * flags mirror the link-local flags for global scope addresses that
         * require separate global-scope DAD.
         */
        struct IPv6Address
        {
            types::IPv6Prefix prefix;

            bool     tentative{false};       ///< Address is undergoing link-local DAD; not yet usable as source.
            bool     valid{false};           ///< Link-local DAD has completed; address is usable.
            bool     globalTentative{false}; ///< Address is undergoing global-scope DAD.
            bool     globalValid{false};     ///< Global-scope DAD has completed.
            bool     deprecated{false};      ///< Preferred lifetime has expired; address stays valid but not preferred for new connections.
            uint32_t expirationId   = 0;     ///< Timer ID for the valid-lifetime expiry event.
            uint32_t preferredLifetime = 0;  ///< Preferred lifetime in seconds.
            uint32_t preferedExpirationId = 0; ///< Timer ID for the preferred-lifetime expiry event.

            /**
             * @brief Transitions the address from tentative to valid after DAD completes.
             * @ingroup INTERFACE_CONFIGS
             *
             * @param local  When true, validates only the link-local DAD flags;
             *               when false, validates the global scope flags.
             */
            void validateAddress(bool local = false);

            friend class MockInterface;
            friend class Internal_NdpTest;
        };

        /**
         * @brief Returns true if the interface has at least one routable (non-link-local) IPv6 address.
         */
        bool hasRoutableAddress();

        // ADD / REMOVE

        /**
         * @brief Adds an IPv6 address as the link-local one or to the global list, as @p local says; the scope is not checked.
         *
         * @param ip     Prefix to assign.
         * @param local  When true, treats the address as link-local.
         * @return Pointer to the newly created @ref IPv6Address entry.
         */
        IPv6Address* addAddress(const types::IPv6Prefix& ip, bool local);

        /**
         * @brief Adds an address to the unique-local list; the range is not checked.
         *
         * @param ip  ULA prefix to assign.
         * @return Pointer to the newly created entry.
         */
        IPv6Address* addUniqueLocalAddress(const types::IPv6Prefix& ip);

        /**
         * @brief Adds an address to the global list; the range is not checked.
         *
         * @param ip  Global unicast prefix to assign.
         * @return Pointer to the newly created entry.
         */
        IPv6Address* addGlobalAddress(const types::IPv6Prefix& ip);

        /// @brief Removes the link-local address; no timer is cancelled.
        void removeLocalAddress();

        /**
         * @brief Removes the address matching @p prefix from whichever address list contains it.
         *
         * @param prefix  Address and prefix length to remove.
         */
        void removeAddress(const types::IPv6Prefix& prefix);

        /// @brief True while @p entry is still one of this interface's address entries.
        bool holds(const IPv6Address* entry) const;

        /// @brief Removes every global and unique-local address, and the link-local one when @p local is true; no timer is cancelled.
        void removeAllAddresses(bool local = false);

        /**
         * @brief Calls @ref IPv6Address::validateAddress on all global unicast entries.
         *
         * Used after global-scope DAD completes to mark all pending global
         * addresses as valid simultaneously.
         */
        void validateGlobalAddresses();

        /**
         * @brief Calls @ref IPv6Address::validateAddress on the link-local address.
         */
        void validateLinkLocalAddress();

        // ADDRESS ACCESSORS

        /**
         * @brief Writes the link-local address into @p out and returns @p out.
         *
         * @param out  16-byte output buffer in network order.
         * @return Pointer to @p out, or nullptr if no link-local address exists.
         */
        uint8_t* getLocalAddress(uint8_t* out) const;

        /**
         * @brief Writes the first address of the global list into @p out, whether or not it is valid.
         *
         * @param out  16-byte output buffer in network order.
         * @return Pointer to @p out, or nullptr if the global list is empty.
         */
        uint8_t* getGlobalUnicast(uint8_t* out) const;

        /**
         * @brief Writes the first address of the unique-local list into @p out, whether or not it is valid.
         *
         * @param out  16-byte output buffer in network order.
         * @return Pointer to @p out, or nullptr if the unique-local list is empty.
         */
        uint8_t* getLocalUnicast(uint8_t* out) const;

        /// @brief Returns the link-local address (unspecified if none is assigned).
        types::IPv6Address getLocalAddress() const;

        /// @brief Returns the first address of the global list, valid or not (unspecified if the list is empty).
        types::IPv6Address getGlobalUnicast() const;

        /// @brief Returns the first address of the unique-local list, valid or not (unspecified if the list is empty).
        types::IPv6Address getLocalUnicast() const;

        /// @brief Returns true if the interface holds the given 16-byte network-order IPv6 address (any scope).
        bool hasAddress(const uint8_t* addr);

        /// @brief Returns true if the interface holds @p addr in any address list.
        bool hasAddress(types::IPv6Address addr);

        /// @brief Returns true if the link-local address matches the given raw address and prefix length.
        bool hasLocalAddress(const uint8_t* addr, uint8_t len) const;

        /// @brief Returns true if any global unicast address matches the given raw address and prefix length.
        bool hasGlobalUnicast(const uint8_t* addr, uint8_t len) const;

        /// @brief Returns true if any ULA matches the given raw address and prefix length.
        bool hasLocalUnicast(const uint8_t* addr, uint8_t len) const;

        /// @brief Returns true if the link-local address matches @p prefix.
        bool hasLocalAddress(const types::IPv6Prefix& prefix) const;

        /// @brief Returns true if any global unicast address matches @p prefix.
        bool hasGlobalUnicast(const types::IPv6Prefix& prefix) const;

        /// @brief Returns true if any ULA matches @p prefix.
        bool hasLocalUnicast(const types::IPv6Prefix& prefix) const;

        /**
         * @brief Writes the link-local address into @p out and returns its prefix length.
         *
         * @param out  16-byte output buffer for the address, in network order.
         * @return The link-local prefix length in bits, or 0 if no link-local address is set.
         */
        uint8_t getLocalPrefix(uint8_t* out) const;

        /**
         * @brief Writes the first global unicast address into @p out and returns its prefix length.
         *
         * @param out  16-byte output buffer for the address, in network order.
         * @return The global unicast prefix length in bits, or 0 if none is configured.
         */
        uint8_t getGlobalUnicastPrefix(uint8_t* out) const;

        /**
         * @brief Writes the first unique-local address into @p out and returns its prefix length.
         *
         * @param out  16-byte output buffer for the address, in network order.
         * @return The ULA prefix length in bits, or 0 if none is configured.
         */
        uint8_t getLocalUnicastPrefix(uint8_t* out) const;

        /// @brief Returns the link-local address as a prefix (address + length).
        types::IPv6Prefix getLocalPrefix() const;

        /// @brief Returns the first global unicast address as a prefix.
        types::IPv6Prefix getGlobalUnicastPrefix() const;

        /// @brief Returns the first ULA as a prefix.
        types::IPv6Prefix getLocalUnicastPrefix() const;

        uint8_t getLocalMask() const;

        uint8_t getGlobalUnicastMask() const;

        uint8_t getLocalUnicastMask() const;

        /// @brief Returns a list of all routable (non-link-local) IPv6 addresses.
        std::vector<types::IPv6Address> getRoutableList() const;

        std::vector<types::IPv6Address> getGlobalList() const;

        /// @brief Returns a list of all ULA addresses.
        std::vector<types::IPv6Address> getLocalList() const;

        /**
         * @brief Returns the list of routable (non-link-local) prefixes.
         *
         * @param maintainAddress  When true, host bits are preserved in the returned prefixes.
         * @return The global list's prefixes followed by the unique-local list's.
         */
        std::vector<types::IPv6Prefix> getRoutablePrefixList(bool maintainAddress = false) const;

        /**
         * @brief Returns the list of global unicast prefixes.
         *
         * @param maintainAddress  When true, host bits are preserved in the returned prefixes.
         * @return The global list's prefixes.
         */
        std::vector<types::IPv6Prefix> getGlobalPrefixList(bool maintainAddress = false) const;

        /**
         * @brief Returns the list of unique-local prefixes.
         *
         * @param maintainAddress  When true, host bits are preserved in the returned prefixes.
         * @return The unique-local list's prefixes.
         */
        std::vector<types::IPv6Prefix> getLocalPrefixList(bool maintainAddress = false) const;

        /// @brief Returns the set of all routable (non-link-local) IPv6 addresses.
        std::unordered_set<types::IPv6Address> getRoutableSet() const;

        std::unordered_set<types::IPv6Address> getGlobalSet() const;

        /// @brief Returns the set of all ULA addresses.
        std::unordered_set<types::IPv6Address> getUniqueSet() const;

        /// @brief Returns the set of routable prefixes; host bits are preserved when @p maintainAddress is true.
        std::unordered_set<types::IPv6Prefix> getRoutablePrefixSet(bool maintainAddress = false) const;

        /// @brief Returns the set of global unicast prefixes; host bits are preserved when @p maintainAddress is true.
        std::unordered_set<types::IPv6Prefix> getGlobalPrefixSet(bool maintainAddress = false) const;

        /// @brief Returns the set of ULA prefixes; host bits are preserved when @p maintainAddress is true.
        std::unordered_set<types::IPv6Prefix> getUniquePrefixSet(bool maintainAddress = false) const;

        std::atomic<uint16_t> mtu{1500};       ///< IPv6 MTU.
        std::atomic<bool>     mtuLocal{false};  ///< True if IPv6 MTU was explicitly configured.

    private:
        core::TimeManager& timeManager;
        mutable std::mutex ipMutex;          ///< Guards local/global address vector.

        IPv6Address*              linkLocalAddress   = nullptr; ///< The single link-local address, if assigned.
        std::vector<IPv6Address*> globalAddresses;              ///< Heap-allocated global unicast entries.
        std::vector<IPv6Address*> uniqueLocalAddresses{};       ///< Heap-allocated ULA entries.

        /**
         * @brief Cancels the preferred and valid lifetime timers of @p addr.
         *
         * @param addr  Address whose timer IDs should be cancelled.
         */
        void cancelTimers(IPv6Address& addr);

        friend class MockInterface;
        friend class Interface;
        friend class infrastructure::Ndp;
        friend class Internal_NdpTest;
    } ipv6;


    /**
     * @brief DHCPv6 client/relay configuration attached to this interface.
     * @ingroup INTERFACE_CONFIGS
     *
     * `configs` points to the DHCPv6 interface options (IA type, prefix
     * delegation, etc.). `dhcpNetworks` lists the DHCP network scopes this
     * interface participates in as a relay or server.
     */
    struct Dhcpv6
    {
        services::dhcp::InterfaceConfigs*       configs      = nullptr; ///< DHCPv6 interface options; null if DHCPv6 is not enabled.
        std::vector<services::dhcp::Dhcpv6Network*> dhcpNetworks;         ///< DHCP network scopes served or relayed on this interface.
    } dhcpv6;

private:
    friend class Interface;

    config::InterfaceRegistry& configs; ///< This interface's config registry, not owned; source of truth for all configurable parameters.

    std::atomic<types::Mac> macAddress; ///< Cached MAC address; updated by @ref syncMac when the config changes.
};

} // namespace interface

#endif // INTERFACE_CONFIGS_H
