/**
 * @file DhcpShow.h
 * @brief The DHCP bindings `show ip dhcp binding` reads.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_DHCP_SHOW_H
#define SHOW_DHCP_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/data/Stat.hpp"

namespace services::dhcp
{
class DhcpServer;
class IPv4LeaseManager;
}

namespace show::dhcp
{
/// @brief How a binding was made, printed by its label.
enum class BindingType : uint8_t { AUTOMATIC [[= utils::Label{"Automatic"}]] };

/// @brief Where a binding stands, printed by its label.
enum class BindingState : uint8_t { ACTIVE [[= utils::Label{"Active"}]] };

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
    /// @brief Reads @p server, normally Global's; null when none is running.
    explicit Stat(services::dhcp::DhcpServer* server) : server(server) {}

    /// @brief Reads the lease stores @p scopes directly, one per scope; they must outlive the stat.
    explicit Stat(std::vector<const services::dhcp::IPv4LeaseManager*> scopes) : scopes(std::move(scopes)) {}

    /// @brief Every lease of every scope, read now.
    std::vector<BindingStat> bindings() const;

private:
    services::dhcp::DhcpServer* server = nullptr;                     ///< Read when set.
    std::vector<const services::dhcp::IPv4LeaseManager*> scopes;       ///< Read when no server is set.
};
}

#endif // SHOW_DHCP_SHOW_H
