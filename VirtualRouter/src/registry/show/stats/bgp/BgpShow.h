/**
 * @file BgpShow.h
 * @brief The stats `show bgp summary` formats read: one per peer, and the process itself.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_BGP_SHOW_H
#define SHOW_BGP_SHOW_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "types/IPAddress.h"
#include "registry/config/router/BgpRegistry.h"
#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"
#include "registry/show/data/StatReflection.hpp"
#include "registry/show/stats/global/ProtocolsShow.h"

namespace routing::bgp
{
class BgpProcess;
class Neighbor;
}

namespace show::bgp
{
/// @brief routing::bgp::FsmState, in declaration order, printed by its label.
enum class FsmState : uint8_t
{
    IDLE [[= utils::Label{"Idle"}]],
    CONNECT [[= utils::Label{"Connect"}]],
    ACTIVE [[= utils::Label{"Active"}]],
    OPEN_SENT [[= utils::Label{"OpenSent"}]],
    OPEN_CONFIRM [[= utils::Label{"OpenConfirm"}]],
    ESTABLISHED [[= utils::Label{"Established"}]]
};

/// @brief Whether a peer is in another AS, printed by its label.
enum class LinkType : uint8_t
{
    INTERNAL [[= utils::Label{"internal"}]],
    EXTERNAL [[= utils::Label{"external"}]]
};

/**
 * @brief One BGP peer as a format reads it; member names are the ones bgp-process-summary.xml and bgp-process-neighbors.xml spell.
 *
 * Everything the peer or its session holds is read from the live routing::bgp::Neighbor; the message counts and the
 * moment the session came up are kept here, the only place they live.
 */
struct Neighbor : StatRoot<Neighbor, config::BgpNeighborSessionRegistry>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /**
     * @brief Builds the row of one peer.
     *
     * @param owner The peer this row describes; must outlive the stat.
     * @param reg   The peer's session registry; must outlive the stat.
     */
    Neighbor(routing::bgp::Neighbor& owner, config::BgpNeighborSessionRegistry& reg) : StatRoot(reg), owner(owner) {}

    types::IPAddress neighbor_address() const;
    std::string neighbor_vrf() const;                 ///< The VRF the peering runs in; the default VRF is spelled "default".
    types::IPv4Address neighbor_router_id() const;    ///< Unspecified until the peer's OPEN arrives.
    LinkType neighbor_link_type() const;
    FsmState neighbor_state() const;                  ///< Idle while the peer has no session.
    StatView<&config::BgpNeighborSessionRegistry::REMOTE_AS> neighbor_remote_as; ///< Empty until `remote-as` is configured.
    std::atomic<uint64_t> neighbor_msg_rcvd{0};
    std::atomic<uint64_t> neighbor_msg_sent{0};

    /// @brief True when the session is established.
    bool neighbor_established() const { return neighbor_state() == FsmState::ESTABLISHED; }

    /// @brief Seconds the session has been established, read against the clock at the moment of the fetch; 0 while it is not.
    uint64_t neighbor_uptime() const { return show::secondsSince(upSince.load(std::memory_order_relaxed)); }

    /**
     * @brief Stamps the clock when the session becomes established and clears it when it leaves.
     * @param established True when the session just reached Established.
     */
    void set_established(bool established)
    {
        upSince.store(established ? std::chrono::steady_clock::now().time_since_epoch().count() : 0, std::memory_order_relaxed);
    }

    void count_sent() { neighbor_msg_sent.fetch_add(1, std::memory_order_relaxed); }
    void count_received() { neighbor_msg_rcvd.fetch_add(1, std::memory_order_relaxed); }

private:
    routing::bgp::Neighbor& owner;
    std::atomic<int64_t> upSince{0}; ///< steady_clock ticks the session became established at; 0 while it is not.
};
static_assert(refl::threadSafeMembers<Neighbor>(), "a Neighbor stat member must be const, an atomic, or a StatList");

/// @brief The BGP process as a format reads it; the router id is read from the live routing::bgp::BgpProcess.
struct Bgp : StatRoot<Bgp, config::BgpRegistry>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /**
     * @brief Builds the stat of the BGP process.
     *
     * @param owner The process this stat describes; must outlive the stat.
     * @param reg   The process's registry; must outlive the stat.
     */
    Bgp(routing::bgp::BgpProcess& owner, config::BgpRegistry& reg) : StatRoot(reg), owner(owner) {}

    StatView<&config::BgpRegistry::AUTONOMOUS_SYSTEM> as_number;
    types::IPv4Address router_id() const;       ///< Unspecified until the process settles on one.
    StatRefs<Neighbor> neighbors() const;       ///< Every peer, borrowed from the rows the peer objects own.

    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        return {ProtocolStat("bgp " + std::to_string(registry().get<&config::BgpRegistry::AUTONOMOUS_SYSTEM>().load()), router_id(), {})};
    }

    std::string vrfs() const;                   ///< The VRFs the process runs in, comma-separated; the default VRF is spelled "default".

private:
    routing::bgp::BgpProcess& owner;
};
}

#endif // SHOW_BGP_SHOW_H
