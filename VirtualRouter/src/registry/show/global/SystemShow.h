/**
 * @file SystemShow.h
 * @brief The rows Global's stat lists for `show vrf`, `show ip prefix-list` and the config shows, the DHCP binding stat, and the stat of a show the router has no feature for.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_SYSTEM_SHOW_H
#define SHOW_SYSTEM_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <IPAddress.h>
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace core
{
class VirtualRouter;
}

namespace services::dhcp
{
class DhcpServer;
class IPv4LeaseManager;
}

namespace show::vrf
{
/**
 * @brief One VRF as `show vrf` reads it; member names are the ones vrf.xml spells.
 *
 * The routing instance owns it and Global's stat lists it; each prop reads the live instance when a format asks.
 */
struct Vrf : StatBase<Vrf>
{
    /// @param owner The routing instance that holds this stat.
    explicit Vrf(core::VirtualRouter& owner) : owner(owner) {}

    std::string vrf_name() const;
    const std::string vrf_default_rd{};                 ///< Empty: the router has no route distinguishers.
    std::string vrf_protocols() const;                  ///< The enabled address families, comma-separated, e.g. "ipv4,ipv6".
    interface::InterfaceKey vrf_interface() const;      ///< The first interface by name; empty when the VRF has none.
    std::string vrf_extra_interfaces() const;           ///< One interface per line, for the rest.

private:
    // The VRF's interfaces in name order, read from the interface registries.
    std::vector<interface::InterfaceKey> interfaceNames() const;

    core::VirtualRouter& owner;
};
}

namespace show::dhcp
{
/// @brief How a binding was made, printed by its label.
enum class BindingType : uint8_t { AUTOMATIC [[= show::Label{"Automatic"}]], COUNT };

/// @brief Where a binding stands, printed by its label.
enum class BindingState : uint8_t { ACTIVE [[= show::Label{"Active"}]], COUNT };

/// @brief One DHCP binding as `show ip dhcp binding` reads it; built per fetch from the lease store, so immutable.
struct BindingStat : StatBase<BindingStat>
{
    BindingStat(types::IPv4Address address, std::string client_id, std::string lease_expiration)
        : address(address), client_id(std::move(client_id)), lease_expiration(std::move(lease_expiration)) {}

    const types::IPv4Address address;
    const std::string client_id;                           ///< The client identifier the lease store keeps, as received.
    const std::string lease_expiration;                    ///< Wall-clock time the lease ends.
    const BindingType type = BindingType::AUTOMATIC;       ///< The server only hands out automatic bindings.
    const BindingState state = BindingState::ACTIVE;       ///< The lease store keeps only live leases.
    const ::interface::InterfaceKey interface{};           ///< Empty: the lease store does not record the interface.
};

/// @brief The leases of every DHCP scope of a DHCP server, read from the lease stores on every fetch; built per command.
class Stat : public StatBase<Stat>
{
public:
    /// @param server The server to read, normally Global's; null when none is running.
    explicit Stat(services::dhcp::DhcpServer* server) : server(server) {}

    /// @param scopes The lease stores to read directly, one per scope; they must outlive the stat.
    explicit Stat(std::vector<const services::dhcp::IPv4LeaseManager*> scopes) : scopes(std::move(scopes)) {}

    /// @brief Every lease of every scope, read now.
    std::vector<BindingStat> bindings() const;

private:
    services::dhcp::DhcpServer* server = nullptr;                     ///< Read when set.
    std::vector<const services::dhcp::IPv4LeaseManager*> scopes;       ///< Read when no server is set.
};
}

namespace show::prefixlist
{
/// @brief What an entry does with a matching prefix, printed by its label.
enum class Action : uint8_t
{
    PERMIT [[= show::Label{"permit"}]],
    DENY [[= show::Label{"deny"}]],
    COUNT
};

/// @brief One entry of a prefix list; built per fetch from the registry, so immutable.
struct EntryStat : StatBase<EntryStat>
{
    EntryStat(uint32_t sequence, Action action, types::IPPrefix prefix, uint8_t ge, uint8_t le)
        : entry_sequence(sequence), entry_action(action), entry_prefix(prefix), entry_ge(ge), entry_le(le) {}

    const uint32_t entry_sequence;
    const Action entry_action;
    const types::IPPrefix entry_prefix;
    const uint8_t entry_ge;     ///< Prefix length; 0 when the entry has no lower length bound.
    const uint8_t entry_le;     ///< Prefix length; 0 when it has no upper one.
};

/// @brief One named prefix list with its entries in sequence order.
struct ListStat : StatBase<ListStat>
{
    ListStat(std::string name, std::vector<EntryStat> entries)
        : pl_name(std::move(name)), pl_entry_count(static_cast<uint32_t>(entries.size())), pl_entries(std::move(entries)) {}

    const std::string pl_name;
    const uint32_t pl_entry_count;
    const std::vector<EntryStat> pl_entries;
};
}

namespace show::runningconfig
{
/// @brief One line of the running configuration.
struct RunningLine : StatBase<RunningLine>
{
    explicit RunningLine(std::string text) : running_line(std::move(text)) {}

    const std::string running_line;
};

/// @brief One line of the saved configuration.
struct StartupLine : StatBase<StartupLine>
{
    explicit StartupLine(std::string text) : startup_line(std::move(text)) {}

    const std::string startup_line;
};
}

namespace show::none
{
/**
 * @brief The stat of a show whose feature the router does not have.
 *
 * It has no props, so every `${...}` of the format reads empty and every list is empty: the format prints the state it
 * defines for having nothing to show ("No ... configured") instead of the command being refused.
 */
struct Stat : StatBase<Stat>
{
};
}

#endif // SHOW_SYSTEM_SHOW_H
