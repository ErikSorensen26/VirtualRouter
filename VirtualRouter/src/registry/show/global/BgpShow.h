/**
 * @file BgpShow.h
 * @brief The stats `show bgp summary` formats read: one per peer, and the process itself.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_BGP_SHOW_H
#define SHOW_BGP_SHOW_H

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "registry/show/Dotted.hpp"
#include "registry/show/ShowBuilder.hpp"
#include "registry/show/global/ProtocolsShow.h"

namespace show::bgp
{
/// @brief routing::bgp::FsmState, in declaration order, spelled the way a summary prints a session that is not up.
inline constexpr std::array<std::string_view, 6> fsmNames{"Idle", "Connect", "Active", "OpenSent", "OpenConfirm", "Established"};

/// @brief The FsmState code of an established session.
inline constexpr uint8_t ESTABLISHED = 5;

/// @brief One BGP peer as a format reads it; member names are the ones bgp-process-summary.xml and bgp-process-neighbors.xml spell.
struct Neighbor : StatBase<Neighbor>
{
    Neighbor(std::string address, std::string vrf_name) : neighbor_address(std::move(address)), neighbor_vrf(std::move(vrf_name)) {}

    const std::string neighbor_address;
    const std::string neighbor_vrf;

    uint32_t neighbor_remote_as() const { return remote_as_.load(std::memory_order_relaxed); }
    std::string neighbor_router_id() const { return dotted(rid_.load(std::memory_order_relaxed)); }
    std::string neighbor_link_type() const { return ebgp_.load(std::memory_order_relaxed) ? "external" : "internal"; }

    std::string neighbor_state() const
    {
        const uint8_t s = state_.load(std::memory_order_relaxed);
        return std::string(s < fsmNames.size() ? fsmNames[s] : std::string_view{"Unknown"});
    }

    /// @brief "true" or "false": the text a format's `if="${neighbor_established}"` test reads.
    std::string neighbor_established() const
    {
        return state_.load(std::memory_order_relaxed) == ESTABLISHED ? "true" : "false";
    }

    uint64_t neighbor_msg_rcvd() const { return rcvd_.load(std::memory_order_relaxed); }
    uint64_t neighbor_msg_sent() const { return sent_.load(std::memory_order_relaxed); }

    /// @brief Seconds the session has been established, read against the clock at the moment of the fetch; 0 while it is not.
    uint64_t neighbor_uptime() const
    {
        const int64_t since = up_since_.load(std::memory_order_relaxed);
        if (since == 0) return 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::duration(now - since)).count());
    }

    /// @brief Publishes the session's FSM state, stamping the clock when it becomes established and clearing it when it leaves.
    void set_state(uint8_t state)
    {
        const uint8_t old = state_.exchange(state, std::memory_order_relaxed);
        if (state == ESTABLISHED && old != ESTABLISHED)
            up_since_.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
        else if (state != ESTABLISHED)
            up_since_.store(0, std::memory_order_relaxed);
    }

    void set_remote_as(uint32_t as) { remote_as_.store(as, std::memory_order_relaxed); }
    void set_router_id(uint32_t rid) { rid_.store(rid, std::memory_order_relaxed); }
    void set_ebgp(bool ebgp) { ebgp_.store(ebgp, std::memory_order_relaxed); }
    void count_sent() { sent_.fetch_add(1, std::memory_order_relaxed); }
    void count_received() { rcvd_.fetch_add(1, std::memory_order_relaxed); }

private:
    std::atomic<uint8_t> state_{0};
    std::atomic<uint32_t> remote_as_{0};
    std::atomic<uint32_t> rid_{0};
    std::atomic<bool> ebgp_{false};
    std::atomic<uint64_t> sent_{0};
    std::atomic<uint64_t> rcvd_{0};
    std::atomic<int64_t> up_since_{0};
};
static_assert(refl::threadSafeMembers<Neighbor>(), "a Neighbor stat member must be const, an atomic, or a StatList");

/// @brief The BGP process as a format reads it.
struct Bgp : StatBase<Bgp>
{
    explicit Bgp(uint32_t as) : as_number(as) {}

    const uint32_t as_number;
    StatList<Neighbor> neighbors;

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("bgp-process-summary") || h == ::utils::tokenHash("bgp-process-neighbors") || h == ::utils::tokenHash("ip-protocols"); }

    std::string router_id() const { return dotted(rid_.load(std::memory_order_relaxed)); }

    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        ProtocolStat row;
        row.protocol = "bgp " + std::to_string(as_number);
        row.router_id = router_id();
        return {row};
    }

    /// @brief The VRFs the process runs in, comma-separated; the default VRF is spelled "default".
    std::string vrfs() const
    {
        std::lock_guard<std::mutex> lock(vrfLock_);
        std::string out;
        for (const std::string& name : vrfs_)
        {
            if (!out.empty()) out += ", ";
            out += vrfLabel(name);
        }
        return out;
    }

    /// @brief Publishes the router id the process settled on.
    void publish(uint32_t rid) { rid_.store(rid, std::memory_order_relaxed); }

    void add_vrf(const std::string& name)
    {
        std::lock_guard<std::mutex> lock(vrfLock_);
        vrfs_.push_back(name);
    }

    void remove_vrf(const std::string& name)
    {
        std::lock_guard<std::mutex> lock(vrfLock_);
        std::erase(vrfs_, name);
    }

private:
    std::atomic<uint32_t> rid_{0};
    mutable std::mutex vrfLock_;
    std::vector<std::string> vrfs_;
};
static_assert(refl::threadSafeMembers<Bgp>(), "a Bgp stat member must be const, an atomic, or a StatList");
}

#endif // SHOW_BGP_SHOW_H
