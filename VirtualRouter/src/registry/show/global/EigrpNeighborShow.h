/**
 * @file EigrpNeighborShow.h
 * @brief The stat of one EIGRP adjacency, apart from the rest of `EigrpShow.h` so the neighbor itself can hold it.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_EIGRP_NEIGHBOR_SHOW_H
#define SHOW_EIGRP_NEIGHBOR_SHOW_H

#include <atomic>
#include <chrono>
#include <cstdint>

#include <IPAddress.h>
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace routing::eigrp
{
class Neighbor;
}

namespace show::eigrp
{
/// @brief One up adjacency as a format reads it; member names are the ones eigrp-neighbors.xml spell. Everything but the handle reads the live routing::eigrp::Neighbor.
struct Neighbor : StatBase<Neighbor>
{
    /// @param owner The adjacency this stat describes; must outlive the stat.
    explicit Neighbor(routing::eigrp::Neighbor& owner) : owner(owner) {}

    types::IPAddress neighbor_address() const;          ///< The neighbor's source address.
    interface::InterfaceKey neighbor_interface() const; ///< The interface it was learned on.
    std::atomic<uint32_t> neighbor_handle{0};           ///< Order the adjacency came up in, oldest first from 0; set when it comes up.
    uint32_t neighbor_hold() const;                     ///< The hold time the neighbor advertised, in seconds.
    uint32_t neighbor_srtt() const;                     ///< Smoothed round-trip time, in milliseconds.
    uint32_t neighbor_rto() const;                      ///< Retransmission timeout, in milliseconds.
    uint32_t neighbor_queue_count() const;              ///< Reliable packets waiting on this neighbor's ACK.
    uint32_t neighbor_sequence() const;                 ///< Highest sequence number received from it.
    /// @brief Seconds the adjacency has been up, read against the clock at the moment of the fetch; 0 while it is not.
    uint64_t neighbor_uptime() const
    {
        const int64_t since = upSince.load(std::memory_order_relaxed);
        if (since == 0) return 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::duration(now - since)).count());
    }

    /**
     * @brief Stamps the handle and the clock as the adjacency comes up.
     * @param handle The order it came up in, as the process numbers its adjacencies.
     */
    void came_up(uint32_t handle)
    {
        neighbor_handle.store(handle, std::memory_order_relaxed);
        upSince.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    }

private:
    std::atomic<int64_t> upSince{0}; ///< When the adjacency came up, in steady-clock ticks; 0 until it does; kept only here.
    routing::eigrp::Neighbor& owner;
};
static_assert(refl::threadSafeMembers<Neighbor>(), "a Neighbor stat member must be const, an atomic, or a StatList");
}

#endif // SHOW_EIGRP_NEIGHBOR_SHOW_H
