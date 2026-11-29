/**
 * @file PrivilegedActions.h
 * @brief Actions bound from the PrivilegedExec grammar: `show running-config`, `show version`, `show arp`, `show interfaces`, `show ip interface brief`, `show ip route`, `write`.
 * @ingroup ACTION
 */

#ifndef ACTION_PRIVILEGED_ACTIONS_HPP
#define ACTION_PRIVILEGED_ACTIONS_HPP

#include <cstdint>
#include <string_view>

#include "interface/configs/InterfaceType.hpp"
#include "registry/action/ActionBuilder.hpp"
#include "registry/show/ShowRenderer.h"
#include "cli/modes/Context.hpp"

namespace action
{
/// @brief The PrivilegedExec grammar's entries; the order here is the order of their handlers below.
enum class PrivExec
{
    SHOW_RUNNING_CONFIG,
    SHOW_VERSION,
    SHOW_ARP,
    SHOW_IP_INTERFACE_BRIEF,
    SHOW_INTERFACES,
    SHOW_IP_ROUTE,
    SHOW_CLOCK,
    SHOW_IPV6_INTERFACE_BRIEF,
    SHOW_VRF,
    SHOW_IPV6_ROUTE,
    SHOW_IP_ROUTE_SUMMARY,
    SHOW_IP_INTERFACE,
    SHOW_IP_DHCP_BINDING,
    SHOW_STARTUP_CONFIG,
    SHOW_IP_PREFIX_LIST,
    SHOW_HISTORY,
    WRITE_TERMINAL,
    WRITE_MEMORY,
    WRITE_ERASE,
    COUNT
};

/// @brief One handler per @ref PrivExec entry, plus the format accessor each show entry renders.
namespace PrivExecHandlers
{
    consteval std::string_view SHOW_VERSION_FORMAT() { return "version"; }

    void SHOW_RUNNING_CONFIG_FN(cli::Context&, interface::InterfaceKey&);

    inline void SHOW_VERSION_FN(cli::Context& ctx, std::vector<uint32_t>& words)
    {
        runShow(ctx, SHOW_VERSION_FORMAT(), std::span<const uint32_t>{words});
    }

    consteval std::string_view SHOW_ARP_FORMAT() { return "arp"; }

    void SHOW_ARP_FN(cli::Context&, interface::InterfaceKey&);

    consteval std::string_view SHOW_IP_INTERFACE_BRIEF_FORMAT() { return "ip-interface-brief"; }

    void SHOW_IP_INTERFACE_BRIEF_FN(cli::Context&, interface::InterfaceKey&);

    consteval std::string_view SHOW_INTERFACES_FORMAT() { return "interfaces"; }

    void SHOW_INTERFACES_FN(cli::Context&, interface::InterfaceKey&);

    consteval std::string_view SHOW_IP_ROUTE_FORMAT() { return "ip-route"; }

    void SHOW_IP_ROUTE_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_CLOCK_FORMAT() { return "clock"; }

    void SHOW_CLOCK_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_IPV6_INTERFACE_BRIEF_FORMAT() { return "ipv6-interface-brief"; }

    void SHOW_IPV6_INTERFACE_BRIEF_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_VRF_FORMAT() { return "vrf"; }

    void SHOW_VRF_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_IPV6_ROUTE_FORMAT() { return "ipv6-route"; }

    void SHOW_IPV6_ROUTE_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_IP_ROUTE_SUMMARY_FORMAT() { return "ip-route-summary"; }

    void SHOW_IP_ROUTE_SUMMARY_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_IP_INTERFACE_FORMAT() { return "ip-interface-detail"; }

    void SHOW_IP_INTERFACE_FN(cli::Context&, interface::InterfaceKey&);

    consteval std::string_view SHOW_IP_DHCP_BINDING_FORMAT() { return "ip-dhcp-binding"; }

    void SHOW_IP_DHCP_BINDING_FN(cli::Context&, std::vector<uint32_t>&);

    void SHOW_STARTUP_CONFIG_FN(cli::Context&);

    consteval std::string_view SHOW_IP_PREFIX_LIST_FORMAT() { return "ip-prefix-list"; }

    void SHOW_IP_PREFIX_LIST_FN(cli::Context&, std::vector<uint32_t>&);

    consteval std::string_view SHOW_HISTORY_FORMAT() { return "history"; }

    void SHOW_HISTORY_FN(cli::Context&, std::vector<uint32_t>&);

    void WRITE_TERMINAL_FN(cli::Context&);
    void WRITE_MEMORY_FN(cli::Context&);
    void WRITE_ERASE_FN(cli::Context&);
}

static_assert(refl::namesMatch<PrivExec, ^^PrivExecHandlers>(),
    "the PrivExec enum and its handlers namespace must name the same entries in the same order");

/// @brief Binds the PrivExec tag to the context its handlers take and the namespace holding them.
template <>
struct ActionGroup<PrivExec>
{
    using Context = cli::Context;
    static constexpr std::meta::info ns = ^^PrivExecHandlers;
};
}

#endif // ACTION_PRIVILEGED_ACTIONS_HPP
