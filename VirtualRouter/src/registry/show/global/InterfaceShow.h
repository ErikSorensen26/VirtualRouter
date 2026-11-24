/**
 * @file InterfaceShow.h
 * @brief The stat `show interfaces` and `show ip interface brief` hand their formats (show/formats/interfaces.xml, ip-interface-brief.xml).
 */

#ifndef SHOW_INTERFACE_SHOW_H
#define SHOW_INTERFACE_SHOW_H

#include <cstdint>
#include <string>
#include <vector>

#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace core
{
class Global;
}

namespace show::interfaces
{
/// @brief One interface as `show ip interface brief` and `show interfaces` read it; counters the router does not keep are zero.
struct InterfaceStat : StatBase<InterfaceStat>
{
    InterfaceStat() = default;

    std::string name;                 ///< "GigabitEthernet 0".
    std::string interface;            ///< Same as name; the column key the brief format uses.
    std::string vrf;
    std::string ip_address;           ///< Primary IPv4 address without a mask; empty when unassigned.
    std::string ipv4_address;         ///< Primary IPv4 address with its mask length; empty when unassigned.
    std::string ip_enabled = "false"; ///< "true" when the interface has an IPv4 address.
    std::string broadcast_address;    ///< The limited broadcast address, when IPv4 is enabled.
    std::string proxy_arp = "false";  ///< "true" when the router answers ARP for routes it can reach.
    std::string icmp_redirects;       ///< "always sent" or "never sent".
    std::string status;               ///< "up", "down" or "administratively down".
    std::string protocol;             ///< "up" or "down".
    std::string admin_up;             ///< "true" or "false": the text the format's `if=` tests read.
    std::string line_up;              ///< "true" or "false".
    std::string hardware = "Ethernet";
    std::string mac_address;
    std::string burned_in_address;
    std::string description;
    std::string encapsulation = "ARPA";
    std::string loopback = "false";
    std::string queueing_strategy = "fifo";
    std::string arp_type = "ARPA";
    std::string keepalive;
    std::string vlan_id;
    uint32_t mtu = 0;
    uint32_t bandwidth = 0;           ///< Kbit/sec.
    uint32_t delay = 10;              ///< Microseconds.
    uint32_t reliability = 255;
    uint32_t txload = 1;
    uint32_t rxload = 1;
    uint32_t arp_timeout = 14400;     ///< Seconds.
    uint64_t packets_input = 0;
    uint64_t packets_output = 0;
    uint64_t bytes_input = 0;
    uint64_t bytes_output = 0;
    uint64_t input_bps = 0;
    uint64_t output_bps = 0;
    uint64_t input_pps = 0;
    uint64_t output_pps = 0;
    uint32_t last_input = 0;
    uint32_t last_output = 0;
    uint32_t output_hang = 0;
    uint32_t last_clearing = 0;
    uint32_t input_queue_size = 0;
    uint32_t input_queue_max = 75;
    uint32_t input_queue_drops = 0;
    uint32_t input_queue_flushes = 0;
    uint32_t output_queue_size = 0;
    uint32_t output_queue_max = 40;
    uint32_t total_output_drops = 0;
    uint64_t broadcasts_received = 0;
    uint64_t broadcasts_sent = 0;
    uint64_t multicasts_received = 0;
    uint64_t multicasts_sent = 0;
    uint64_t input_errors = 0;
    uint64_t output_errors = 0;
    uint64_t no_buffer = 0;
    uint64_t runts = 0;
    uint64_t giants = 0;
    uint64_t throttles = 0;
    uint64_t crc = 0;
    uint64_t frame = 0;
    uint64_t overrun = 0;
    uint64_t ignored = 0;
    uint64_t dribble = 0;
    uint64_t underruns = 0;
    uint64_t collisions = 0;
    uint64_t interface_resets = 0;
    uint64_t unknown_protocol_drops = 0;
    uint64_t babbles = 0;
    uint64_t late_collision = 0;
    uint64_t deferred = 0;
    uint64_t lost_carrier = 0;
    uint64_t no_carrier = 0;
    uint64_t output_buffer_failures = 0;
    uint64_t output_buffers_swapped_out = 0;
};

/**
 * @brief Every interface of every VRF as a show reads it.
 *
 * Built per command rather than held by Global: Global's one stat is `show version`, and a prop name is resolved across
 * every list of the root stat, so a second list with a `status` or `name` of its own would answer `show version`'s.
 */
class Stat : public StatRoot<Stat, core::Global>
{
public:
    /// @brief Reads every interface once, sorted by VRF then name; a nonzero @p only narrows it to the interface a line named.
    explicit Stat(core::Global& global, const interface::InterfaceKey& only = {});

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("ip-interface-brief") || h == ::utils::tokenHash("ip-interface-detail") || h == ::utils::tokenHash("interfaces") || h == ::utils::tokenHash("interfaces-description"); }

    std::vector<InterfaceStat> interfaces() const { return rows_; }

private:
    std::vector<InterfaceStat> rows_;
};
}

#endif // SHOW_INTERFACE_SHOW_H
