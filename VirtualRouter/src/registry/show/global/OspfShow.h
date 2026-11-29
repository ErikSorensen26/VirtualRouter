/**
 * @file OspfShow.h
 * @brief The stats `show ip ospf` formats read: one per neighbor, one per interface, and the process itself.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_OSPF_SHOW_H
#define SHOW_OSPF_SHOW_H

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

#include "registry/show/Dotted.hpp"
#include "registry/show/global/OspfDatabaseShow.h"
#include "registry/show/global/ProtocolsShow.h"
#include "registry/show/ShowBuilder.hpp"

namespace show::ospf
{
/// @brief The spellings a show prints for the codes the protocol publishes; each is indexed by its enum's value.
namespace names
{
/// @brief routing::ospf::Neighbor::State, in declaration order.
inline constexpr std::array<std::string_view, 8> state{"DOWN", "ATTEMPT", "INIT", "2WAY", "EXSTART", "EXCHANGE", "LOADING", "FULL"};
/// @brief routing::ospf::Neighbor::Role, in declaration order.
inline constexpr std::array<std::string_view, 3> role{"SLAVE", "MASTER", "NONE"};
/// @brief config::OspfNetworkType, in declaration order.
inline constexpr std::array<std::string_view, 5> network{"BROADCAST", "NON_BROADCAST", "POINT_TO_MULTIPOINT",
                                                         "POINT_TO_MULTIPOINT_BROADCAST", "POINT_TO_POINT"};
/// @brief What an interface reports for itself on its segment.
enum IfState : uint8_t { IF_DOWN, IF_P2P, IF_DR, IF_BDR, IF_DROTHER, IF_COUNT };
inline constexpr std::array<std::string_view, IF_COUNT> ifState{"DOWN", "P2P", "DR", "BDR", "DROTHER"};

/// @brief @p code's spelling in @p table, or "UNKNOWN" for a code the table does not have.
template <typename Table>
std::string_view pick(const Table& table, uint8_t code)
{
    return code < table.size() ? table[code] : std::string_view{"UNKNOWN"};
}
}

/// @brief One OSPF neighbor as a format reads it.
struct Neighbor : StatBase<Neighbor>
{
    Neighbor(std::string address, uint32_t router_id, uint32_t area, std::string interface, uint32_t mtu)
        : neighbor_address(std::move(address)), neighbor_router_id(dotted(router_id)), neighbor_area(dotted(area)),
          neighbor_interface(std::move(interface)), neighbor_mtu(mtu) {}

    const std::string neighbor_address;
    const std::string neighbor_router_id;
    const std::string neighbor_area;
    const std::string neighbor_interface;
    const uint32_t neighbor_mtu;   ///< The MTU it advertised in its DBD packets.

    std::string neighbor_state() const { return std::string(names::pick(names::state, state_.load(std::memory_order_relaxed))); }
    std::string neighbor_role() const { return std::string(names::pick(names::role, role_.load(std::memory_order_relaxed))); }
    uint32_t neighbor_priority() const { return priority_.load(std::memory_order_relaxed); }
    std::string neighbor_dr() const { return dotted(dr_.load(std::memory_order_relaxed)); }
    std::string neighbor_bdr() const { return dotted(bdr_.load(std::memory_order_relaxed)); }

    /// @brief Publishes the values the neighbor's Hellos and state machine change.
    void publish(uint8_t state, uint8_t role, uint8_t priority, uint32_t dr, uint32_t bdr)
    {
        state_.store(state, std::memory_order_relaxed);
        role_.store(role, std::memory_order_relaxed);
        priority_.store(priority, std::memory_order_relaxed);
        dr_.store(dr, std::memory_order_relaxed);
        bdr_.store(bdr, std::memory_order_relaxed);
    }

private:
    std::atomic<uint8_t> state_{0};
    std::atomic<uint8_t> role_{2};
    std::atomic<uint8_t> priority_{0};
    std::atomic<uint32_t> dr_{0};
    std::atomic<uint32_t> bdr_{0};
};
static_assert(refl::threadSafeMembers<Neighbor>(), "a Neighbor stat member must be const, an atomic, or a StatList");

/// @brief One OSPF-enabled interface as a format reads it.
struct Interface : StatBase<Interface>
{
    Interface(std::string name, std::string address, uint32_t area)
        : if_name(std::move(name)), if_address(std::move(address)), if_area(dotted(area)) {}

    const std::string if_name;
    const std::string if_address;
    const std::string if_area;

    std::string if_network_type() const { return std::string(names::pick(names::network, network_.load(std::memory_order_relaxed))); }
    std::string if_state() const { return std::string(names::pick(names::ifState, state_.load(std::memory_order_relaxed))); }
    uint32_t if_cost() const { return cost_.load(std::memory_order_relaxed); }
    uint32_t if_priority() const { return priority_.load(std::memory_order_relaxed); }
    uint32_t if_peers() const { return peers_.load(std::memory_order_relaxed); }

    /// @brief Publishes the values election, config changes and the neighbor table move.
    void publish(uint8_t network, uint8_t state, uint32_t cost, uint8_t priority, uint32_t peers)
    {
        network_.store(network, std::memory_order_relaxed);
        state_.store(state, std::memory_order_relaxed);
        cost_.store(cost, std::memory_order_relaxed);
        priority_.store(priority, std::memory_order_relaxed);
        peers_.store(peers, std::memory_order_relaxed);
    }

private:
    std::atomic<uint8_t> network_{0};
    std::atomic<uint8_t> state_{0};
    std::atomic<uint32_t> cost_{0};
    std::atomic<uint8_t> priority_{0};
    std::atomic<uint32_t> peers_{0};
};
static_assert(refl::threadSafeMembers<Interface>(), "an Interface stat member must be const, an atomic, or a StatList");

/// @brief One OSPF process as a format reads it.
struct Ospf : StatBase<Ospf>
{
    Ospf(std::string family_name, std::string vrf_name, uint32_t id)
        : family(std::move(family_name)), vrf(std::move(vrf_name)), process_id(id) {}

    const std::string family;   ///< "IPv4" or "IPv6".
    const std::string vrf;      ///< The VRF the process runs in.
    const uint32_t process_id;
    StatList<Neighbor> neighbors;
    StatList<Interface> interfaces;

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h)
    {
        return h == ::utils::tokenHash("ospf-neighbors") || h == ::utils::tokenHash("ospf-interfaces") || h == ::utils::tokenHash("ip-protocols") ||
               h == ::utils::tokenHash("ospf-database") || h == ::utils::tokenHash("ospf-database-router") ||
               h == ::utils::tokenHash("ospf-database-network") || h == ::utils::tokenHash("ospf-database-summary") ||
               h == ::utils::tokenHash("ospf-database-asbr-summary") || h == ::utils::tokenHash("ospf-database-external") ||
               h == ::utils::tokenHash("ospf-database-nssa-external");
    }

    /// @brief The database listing: read from the process when asked, since an LSA is not something the process publishes.
    std::vector<show::ospfdb::AreaStat> areas() const
    {
        return lsdbReader_ ? show::ospfdb::areasOf(lsdbReader_()) : std::vector<show::ospfdb::AreaStat>{};
    }

    /// @brief Gives the stat the way to read the process's database; called once by the process that owns it.
    void setLsdbReader(std::function<std::vector<routing::ospf::LsdbRow>()> reader) { lsdbReader_ = std::move(reader); }

    std::string router_id() const { return dotted(rid_.load(std::memory_order_relaxed)); }

    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        ProtocolStat row;
        row.protocol = "ospf " + std::to_string(process_id);
        row.router_id = router_id();
        row.router_type = router_type();
        return {row};
    }

    std::string router_type() const
    {
        const uint8_t f = flags_.load(std::memory_order_relaxed);
        if ((f & ABR) && (f & ASBR)) return "ABR and ASBR";
        if (f & ABR) return "ABR";
        if (f & ASBR) return "ASBR";
        return "internal";
    }

    /// @brief Publishes the router id and which border roles the process holds.
    void publish(uint32_t rid, bool abr, bool asbr)
    {
        rid_.store(rid, std::memory_order_relaxed);
        flags_.store(static_cast<uint8_t>((abr ? ABR : 0) | (asbr ? ASBR : 0)), std::memory_order_relaxed);
    }

private:
    static constexpr uint8_t ABR = 1;
    static constexpr uint8_t ASBR = 2;

    std::function<std::vector<routing::ospf::LsdbRow>()> lsdbReader_;

    std::atomic<uint32_t> rid_{0};
    std::atomic<uint8_t> flags_{0};
};
static_assert(refl::threadSafeMembers<Ospf>(), "an Ospf stat member must be const, an atomic, or a StatList");
}

#endif // SHOW_OSPF_SHOW_H
