// TODO add doxy comment

#ifndef SHOW_EIGRP_SHOW_H
#define SHOW_EIGRP_SHOW_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "registry/show/Dotted.hpp"
#include "registry/show/ShowBuilder.hpp"
#include "registry/show/global/ProtocolsShow.h"
#include "routing/eigrp/topology/TopologyRow.hpp"
#include "interface/configs/InterfaceType.hpp"

#include "types/IPAddress.h"

#include "registry/config/router/EigrpRegistry.h"

namespace show::eigrp
{
struct PathStat : StatBase<PathStat>
{   
    PathStat() = default;

    types::IPAddress path_via;
    uint32_t path_fd;
    uint32_t path_rd;
    interface::InterfaceKey path_interface;
};

enum class TopoState { P, A };

struct PrefixStat : StatBase<PrefixStat>
{
    PrefixStat() = default;

    types::IPPrefix topology_prefix;
    TopoState topology_state;
    uint32_t topology_successors = 0;
    uint32_t topology_fd;
    std::vector<PathStat> paths;
};

struct Neighbor : StatBase<Neighbor>
{
    Neighbor(types::IPAddress addr, uint32_t iface)
        : neighbor_address(std::move(addr)), neighbor_interface(std::move(iface)) {}

    const types::IPAddress neighbor_address;
    const interface::InterfaceKey neighbor_interface;
    std::atomic<uint32_t> neighbor_handle;
    std::atomic<uint32_t> neighbor_hold;
    std::atomic<uint32_t> neighbor_srtt;
    std::atomic<uint32_t> neighbor_rto;
    std::atomic<uint32_t> neighbor_queue_count;
    std::atomic<uint32_t> neighbor_sequence;

    uint64_t neighbor_uptime() const
    {
        const int64_t since = up_since.load();
        if (since == 0) return 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::duration(now - since)).count());
    }

    void came_up(int64_t ticks) { up_since.store(ticks); }

private:
    std::atomic<int64_t> up_since = std::chrono::steady_clock::now().time_since_epoch().count();
};

struct Interface : StatBase<Interface>
{
    explicit Interface(interface::InterfaceKey iface) : if_name(iface) {}

    const interface::InterfaceKey if_name;
    std::atomic<uint32_t> if_peers;
    std::atomic<uint32_t> if_srtt;
};

struct Eigrp : StatBase<Eigrp, config::EigrpRegistry>
{
    Eigrp(config::EigrpRegistry& reg, types::AddressFamily family_name, std::string vrf_name, uint32_t as)
        : StatBase<Eigrp, config::EigrpRegistry>(reg), family(family_name), vrf(std::move(vrf_name)), as_number(as) {}

    const types::AddressFamily family;
    const std::string vrf;
    const uint32_t as_number;
    StatList<&config::EigrpRegistry::NEIGHBOR> neighbors;
    StatList<&config::EigrpRegistry::INTERFACE> interfaces;

    static constexpr bool serves(uint32_t h)
    {
        return h == ::utils::tokenHash("eigrp-neighbors") || h == ::utils::tokenHash("eigrp-interfaces") ||
               h == ::utils::tokenHash("eigrp-topology") || h == ::utils::tokenHash("ip-protocols");
    }

    /// @brief The topology table, read from the process when asked: DUAL's state is not something it publishes.
    std::vector<PrefixStat> topology() const
    {
        std::vector<PrefixStat> out;
        if (!topologyReader_) return out;
        for (const auto& row : topologyReader_().rows) out.push_back(prefixOf(row));
        return out;
    }

    /// @brief The router id as dotted text, or an empty string before the topology reader is attached.
    types::IPAddress router_id() const { return topologyReader_ ? ::show::dotted(topologyReader_().routerId) : std::string{}; }

    /// @brief This process as one row of `show ip protocols`.
    std::vector<ProtocolStat> protocols() const
    {
        ProtocolStat row;
        row.protocol = "eigrp " + std::to_string(as_number);
        row.router_id = router_id();
        return {row};
    }

    /// @brief Gives the stat the way to read the process's topology; called once by the process that owns it.
    void setTopologyReader(std::function<routing::eigrp::TopologySnapshot()> reader) { topologyReader_ = std::move(reader); }

private:
    static PrefixStat prefixOf(const routing::eigrp::TopologyRow& row)
    {
        PrefixStat out;
        out.topology_prefix = row.prefix;
        out.topology_state = row.active ? "A" : "P";
        out.topology_successors = row.successors;
        out.topology_fd = std::to_string(row.feasibleDistance);
        for (const auto& path : row.paths)
        {
            PathStat p;
            p.path_via = path.via;
            p.path_fd = std::to_string(path.feasibleDistance);
            p.path_rd = std::to_string(path.reportedDistance);
            p.path_interface = path.interface;
            out.paths.push_back(std::move(p));
        }
        return out;
    }

    std::function<routing::eigrp::TopologySnapshot()> topologyReader_;
};
static_assert(refl::threadSafeMembers<Eigrp>(), "an Eigrp stat member must be const, an atomic, or a StatList");
}

#endif // SHOW_EIGRP_SHOW_H
