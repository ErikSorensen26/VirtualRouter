/**
 * @file InterfaceShow.h
 * @brief The stat an interface owns, which `show interfaces`, `show ip interface [brief]` and `show ipv6 interface brief` read through Global's stat.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_INTERFACE_SHOW_H
#define SHOW_INTERFACE_SHOW_H

#include <atomic>
#include <cstdint>
#include <string>

#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"
#include "registry/config/interface/InterfaceRegistry.h"

namespace interface
{
class Interface;
}

namespace show::interfaces
{
/// @brief The interface's hardware family, printed by its label.
enum class Hardware { ETHERNET [[= utils::Label{"Ethernet"}]] };

/// @brief The L2 encapsulation, printed by its label.
enum class Encapsulation { ARPA [[= utils::Label{"ARPA"}]] };

/// @brief The receive/transmit queue discipline, printed by its label.
enum class QueueingStrategy { FIFO [[= utils::Label{"fifo"}]] };

/// @brief The ARP entry style, printed by its label.
enum class ArpType { ARPA [[= utils::Label{"ARPA"}]] };

/// @brief An administrative or line state, or the status of a shut-down interface, printed by its label.
enum class LinkState : uint8_t
{
    DOWN [[= utils::Label{"down"}]],
    UP [[= utils::Label{"up"}]],
    ADMINISTRATIVELY_DOWN [[= utils::Label{"administratively down"}]] ///< The status of a shut-down interface.
};

/**
 * @brief One interface as a format reads it; member names are the ones the interface formats spell.
 *
 * The interface owns it and Global's stat lists it through the interface registries. Each prop reads the live
 * interface when a format asks; the counters the router does not keep are constants.
 */
struct Interface : StatRoot<Interface, config::InterfaceRegistry>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /// @brief Describes @p owner, the interface that holds this stat.
    explicit Interface(interface::Interface& owner, config::InterfaceRegistry& reg)
        : show::StatRoot<Interface, config::InterfaceRegistry>(reg), owner(owner)
    {}

    interface::InterfaceKey if_name() const;      ///< "GigabitEthernet 0".
    std::string if_vrf() const;
    types::IPAddress if_ip_address() const;   ///< Primary IPv4 address without a mask; unspecified when unassigned.
    types::IPPrefix if_ipv4_address() const;  ///< Primary IPv4 address with its mask length; unspecified when unassigned.
    bool if_ip_enabled() const;               ///< True when the interface has an IPv4 address.
    types::IPAddress if_broadcast_address() const; ///< The limited broadcast address, when IPv4 is enabled.
    bool if_proxy_arp() const;                ///< The global `ip arp proxy` setting; false when the interface has no VRF.
    std::string if_icmp_redirects() const;    ///< "always sent" when redirects are sent, otherwise "never sent".
    LinkState if_admin_state() const;         ///< Down when the interface is shut down.
    bool if_admin_up() const;                 ///< True unless the interface is shut down.
    bool if_line_up() const;                  ///< True when it is administratively up and has carrier.
    LinkState if_status() const;              ///< Up, down (no carrier), or administratively down.
    LinkState if_protocol() const;            ///< The line protocol: up or down.
    LinkState if_line_state() const;          ///< Up when it is administratively up and has carrier; this is the line protocol.
    std::string if_addresses() const;         ///< IPv6: link-local first, then the routable ones, comma-separated.
    types::Mac if_burned_in_address() const;
    StatView<&config::InterfaceRegistry::MAC_ADDRESS> if_mac_address;
    StatView<&config::InterfaceRegistry::DESCRIPTION> if_description;
    StatView<&config::InterfaceRegistry::MTU> if_mtu;
    StatView<&config::InterfaceRegistry::DELAY> if_delay;                       ///< Microseconds.
    uint32_t if_bandwidth() const;            ///< Kbit/sec.
    uint32_t if_keepalive() const;            ///< Seconds between keepalives; 0 when disabled.
    uint32_t if_arp_timeout() const;          ///< Seconds.
    StatView<&config::InterfaceRegistry::HOLD_QUEUE_IN> if_input_queue_max; ///< Packets.
    StatView<&config::InterfaceRegistry::HOLD_QUEUE_LENGTH> if_output_queue_max; ///< Packets.
    StatView<&config::InterfaceRegistry::LOOPBACK_DRIVER> if_loopback;          ///< True when the loopback driver is set.
    uint16_t if_vlan_id() const;              ///< Always 0.
    uint64_t if_packets_input() const;
    uint32_t if_reliability() const;     ///< Out of 255: 255 scaled down by the share of packets with errors.
    uint32_t if_txload() const;          ///< Out of 255: output rate over bandwidth, at least 1.
    uint32_t if_rxload() const;          ///< Out of 255: input rate over bandwidth, at least 1.

    const Hardware if_hardware = Hardware::ETHERNET;
    const Encapsulation if_encapsulation = Encapsulation::ARPA;
    const QueueingStrategy if_queueing_strategy = QueueingStrategy::FIFO;
    const ArpType if_arp_type = ArpType::ARPA;
    std::atomic<uint64_t> if_packets_output{0};
    std::atomic<uint64_t> if_bytes_input{0};
    std::atomic<uint64_t> if_bytes_output{0};
    std::atomic<uint64_t> if_input_bps{0};
    std::atomic<uint64_t> if_output_bps{0};
    std::atomic<uint64_t> if_input_pps{0};
    std::atomic<uint64_t> if_output_pps{0};
    std::atomic<uint32_t> if_last_input{0};
    std::atomic<uint32_t> if_last_output{0};
    std::atomic<uint32_t> if_output_hang{0};
    std::atomic<uint32_t> if_last_clearing{0};
    std::atomic<uint32_t> if_input_queue_size{0};
    std::atomic<uint32_t> if_input_queue_drops{0};
    std::atomic<uint32_t> if_input_queue_flushes{0};
    std::atomic<uint32_t> if_output_queue_size{0};
    std::atomic<uint32_t> if_total_output_drops{0};
    std::atomic<uint64_t> if_broadcasts_received{0};
    std::atomic<uint64_t> if_broadcasts_sent{0};
    std::atomic<uint64_t> if_multicasts_received{0};
    std::atomic<uint64_t> if_multicasts_sent{0};
    std::atomic<uint64_t> if_input_errors{0};
    std::atomic<uint64_t> if_output_errors{0};
    std::atomic<uint64_t> if_no_buffer{0};
    std::atomic<uint64_t> if_runts{0};
    std::atomic<uint64_t> if_giants{0};
    std::atomic<uint64_t> if_throttles{0};
    std::atomic<uint64_t> if_crc{0};
    std::atomic<uint64_t> if_frame{0};
    std::atomic<uint64_t> if_overrun{0};
    std::atomic<uint64_t> if_ignored{0};
    std::atomic<uint64_t> if_dribble{0};
    std::atomic<uint64_t> if_underruns{0};
    std::atomic<uint64_t> if_collisions{0};
    std::atomic<uint64_t> if_interface_resets{0};
    std::atomic<uint64_t> if_unknown_protocol_drops{0};
    std::atomic<uint64_t> if_babbles{0};
    std::atomic<uint64_t> if_late_collision{0};
    std::atomic<uint64_t> if_deferred{0};
    std::atomic<uint64_t> if_lost_carrier{0};
    std::atomic<uint64_t> if_no_carrier{0};
    std::atomic<uint64_t> if_output_buffer_failures{0};
    std::atomic<uint64_t> if_output_buffers_swapped_out{0};

private:
    interface::Interface& owner;
};
}

#endif // SHOW_INTERFACE_SHOW_H
