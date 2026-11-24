/**
 * @file EigrpShow.h
 * @brief The stats `show eigrp` formats read: one per adjacency, one per prefix and path, and the process itself.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_EIGRP_SHOW_H
#define SHOW_EIGRP_SHOW_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <IPAddress.h>
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/router/EigrpRegistry.h"
#include "registry/serializer/ValueFormat.hpp"
#include "registry/show/Dotted.hpp"
#include "registry/show/ShowBuilder.hpp"
#include "registry/show/global/EigrpInterfaceShow.h"
#include "registry/show/global/EigrpSnapshot.h"
#include "registry/show/global/ProtocolsShow.h"
#include "routing/eigrp/interface/EigrpInterface.h"

namespace show::eigrp
{
/// @brief One up adjacency as a format reads it; member names are the ones eigrp-neighbors.xml spells.
struct Neighbor : StatBase<Neighbor>
{
    Neighbor(types::IPAddress addr, interface::InterfaceKey iface) : neighbor_address(addr), neighbor_interface(iface) {}

    const types::IPAddress neighbor_address;        ///< The neighbor's source address.
    const interface::InterfaceKey neighbor_interface; ///< The interface it was learned on.
    std::atomic<uint32_t> neighbor_handle{0};       ///< Order the adjacency came up in, oldest first from 0.
    std::atomic<uint32_t> neighbor_hold{0};         ///< The hold time the neighbor advertised, in seconds.
    std::atomic<uint32_t> neighbor_srtt{0};         ///< Smoothed round-trip time, in milliseconds.
    std::atomic<uint32_t> neighbor_rto{0};          ///< Retransmission timeout, in milliseconds.
    std::atomic<uint32_t> neighbor_queue_count{0};  ///< Reliable packets waiting on this neighbor's ACK.
    std::atomic<uint32_t> neighbor_sequence{0};     ///< Highest sequence number received from it.

    /// @brief Seconds the adjacency has been up, read against the clock at the moment of the fetch.
    uint64_t neighbor_uptime() const
    {
        const int64_t since = up_since.load();
        if (since == 0) return 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::duration(now - since)).count());
    }

    /**
     * @brief Records the steady_clock tick the adjacency came up at.
     * @param ticks The clock's tick count at the moment the adjacency came up.
     */
    void came_up(int64_t ticks) { up_since.store(ticks); }

private:
    std::atomic<int64_t> up_since{0};
};
static_assert(refl::threadSafeMembers<Neighbor>(), "a Neighbor stat member must be const, an atomic, or a StatList");

/// @brief One EIGRP process as a format reads it; the registry it was built from stays reachable through registry().
struct Eigrp : StatRoot<Eigrp, config::EigrpRegistry>
{
    /**
     * @brief Builds the stat of the process configured by @p reg.
     * @param reg      The process's configuration registry; must outlive the stat.
     * @param family_  The address family the process runs.
     * @param vrf_name The name of the VRF the process runs in; empty for the default VRF.
     * @param as       The autonomous system number the process was configured with.
     */
    Eigrp(config::EigrpRegistry& reg, types::AddressFamily family_, std::string vrf_name, uint32_t as)
        : StatRoot(reg), family(family_), as_number(as), vrf_(std::move(vrf_name)) {}

    const types::AddressFamily family; ///< IPv4 or IPv6.
    const uint32_t as_number;          ///< The autonomous system number.
    StatList<Neighbor> neighbors;      ///< Up adjacencies, newest first; they are not registries, so the process publishes them.
    Traverse<&config::EigrpRegistry::AF_INTERFACE> interfaces; ///< The interfaces EIGRP runs on, read through the registry's af-interface list.

    /// @brief The VRF the process runs in, spelled the way a show prints it.
    std::string vrf() const { return ::show::vrfLabel(vrf_); }

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h)
    {
        return h == ::utils::tokenHash("eigrp-neighbors") || h == ::utils::tokenHash("eigrp-interfaces") ||
               h == ::utils::tokenHash("eigrp-topology") || h == ::utils::tokenHash("ip-protocols");
    }

    /// @brief The topology table, copied by the process on its own queue when asked (EigrpSnapshot.h); empty before a reader is attached.
    std::vector<PrefixStat> topology() const { return topologyReader_ ? topologyReader_().topology : std::vector<PrefixStat>{}; } // snapshot

    /// @brief The router id the process held, read through the same snapshot as the table; 0.0.0.0 before a reader is attached.
    types::IPv4Address router_id() const { return topologyReader_ ? topologyReader_().router_id : types::IPv4Address{}; } // snapshot

    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        ProtocolStat row;
        row.protocol = "eigrp " + std::to_string(as_number);
        row.router_id = config::serializer::formatValue(router_id());
        return {row};
    }

    /**
     * @brief Gives the stat the way to take a topology snapshot; called once by the process that owns it.
     * @param reader Copies the topology on the process's own queue and blocks until it has.
     */
    void setTopologyReader(TopologyReader reader) { topologyReader_ = std::move(reader); } // snapshot

private:
    const std::string vrf_;                                             ///< The VRF's own name; the default VRF is the empty string.
    TopologyReader topologyReader_;     ///< Takes a topology snapshot on the process's queue (EigrpSnapshot.h).
};
static_assert(refl::threadSafeMembers<Eigrp>(), "an Eigrp stat member must be const, an atomic, a StatList or a Traverse");
}

#endif // SHOW_EIGRP_SHOW_H
