/**
 * @file SystemShow.h
 * @brief The small stats of `show clock`, `show ipv6 interface brief` and `show vrf`, each built per command.
 *
 * Each is its own root rather than a list on Global's one stat, for the reason @ref show::interfaces::Stat is.
 */

#ifndef SHOW_SYSTEM_SHOW_H
#define SHOW_SYSTEM_SHOW_H

#include <cstdint>
#include <string>
#include <vector>

#include "registry/show/ShowBuilder.hpp"

namespace core
{
class Global;
}

namespace services::dhcp
{
class DhcpServer;
class IPv4LeaseManager;
}

namespace show::clock
{
/// @brief The wall clock as `show clock` prints it.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("clock"); }

    std::string time() const { return time_; }
    std::string timezone() const { return "UTC"; }
    std::string weekday() const { return weekday_; }
    std::string month() const { return month_; }
    std::string day() const { return day_; }
    std::string year() const { return year_; }
    /// @brief The router has no time source, so its clock is never authoritative.
    std::string synchronized() const { return "false"; }

private:
    std::string time_, weekday_, month_, day_, year_;
};
}

namespace show::ipv6
{
/// @brief One interface as `show ipv6 interface brief` reads it.
struct InterfaceStat : StatBase<InterfaceStat>
{
    InterfaceStat() = default;

    std::string interface;
    std::string admin_state; ///< "up" or "administratively down".
    std::string line_state;  ///< "up" or "down".
    std::string admin_up;    ///< "true" or "false".
    std::string line_up;     ///< "true" or "false".
    std::string addresses;   ///< Comma-separated; empty when the interface has none.
};

/// @brief Every interface of every VRF with its IPv6 addresses.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ipv6-interface-brief"); }

    std::vector<InterfaceStat> interfaces() const { return rows_; }

private:
    std::vector<InterfaceStat> rows_;
};
}

namespace show::vrf
{
/// @brief One VRF as `show vrf` reads it.
struct VrfStat : StatBase<VrfStat>
{
    VrfStat() = default;

    std::string name;
    std::string default_rd;        ///< Empty: the router has no route distinguishers.
    std::string protocols;         ///< "ipv4,ipv6".
    std::string interface;         ///< The first interface.
    std::string extra_interfaces;  ///< One interface per line, for the rest.
};

/// @brief Every VRF, the default first.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("vrf"); }

    std::vector<VrfStat> vrfs() const { return rows_; }

private:
    std::vector<VrfStat> rows_;
};
}

namespace show::dhcp
{
/// @brief One DHCP binding as `show ip dhcp binding` reads it.
struct BindingStat : StatBase<BindingStat>
{
    BindingStat() = default;

    std::string address;
    std::string client_id;
    std::string lease_expiration;  ///< Wall-clock time the lease ends.
    std::string type = "Automatic";
    std::string state = "Active";
    std::string interface;         ///< The lease store does not record the interface; empty.
};

/// @brief The leases of every DHCP scope of a DHCP server, if there is one; built per command.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    /// @param server The server to read, normally Global's; null when none is running.
    Stat(core::Global& global, services::dhcp::DhcpServer* server);

    /// @brief Reads the given lease stores directly, one per scope.
    Stat(core::Global& global, const std::vector<const services::dhcp::IPv4LeaseManager*>& scopes);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ip-dhcp-binding"); }

    std::vector<BindingStat> bindings() const { return rows_; }

private:
    void read(const std::vector<const services::dhcp::IPv4LeaseManager*>& scopes);

    std::vector<BindingStat> rows_;
};
}

namespace show::prefixlist
{
/// @brief One entry of a prefix list.
struct EntryStat : StatBase<EntryStat>
{
    EntryStat() = default;

    std::string sequence;
    std::string action;   ///< "permit" or "deny".
    std::string prefix;
    std::string ge;       ///< Empty when the entry has no lower length bound.
    std::string le;       ///< Empty when it has no upper one.
};

/// @brief One named prefix list with its entries in sequence order.
struct ListStat : StatBase<ListStat>
{
    ListStat() = default;

    std::string name;
    uint32_t entry_count = 0;
    std::vector<EntryStat> entries;
};

/// @brief The IPv4 prefix lists of the configuration; built per command.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    /// @param only When set, just the list of that name.
    explicit Stat(core::Global& global, const std::string& only = {});

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ip-prefix-list"); }

    std::vector<ListStat> prefix_lists() const { return rows_; }

private:
    std::vector<ListStat> rows_;
};
}

namespace show::history
{
/// @brief One command a terminal session recorded.
struct CommandStat : StatBase<CommandStat>
{
    CommandStat() = default;
    explicit CommandStat(std::string text) : command(std::move(text)) {}

    std::string command;
};

/// @brief The commands a terminal session recorded, oldest first; built per command.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    Stat(core::Global& global, const std::vector<std::string>& commands);

    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("history"); }

    std::vector<CommandStat> history() const { return rows_; }

private:
    std::vector<CommandStat> rows_;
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
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global) : StatRoot(global) {}

    static constexpr bool serves(uint32_t) { return true; }
};
}

#endif // SHOW_SYSTEM_SHOW_H
