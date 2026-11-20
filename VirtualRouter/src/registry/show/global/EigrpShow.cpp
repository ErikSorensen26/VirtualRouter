// EigrpShow.cpp

#include "EigrpShow.h"

#include <algorithm>
#include <chrono>
#include <limits>

#include "core/VirtualRouter.h"
#include "routing/eigrp/core/Eigrp.h"
#include "routing/eigrp/core/Topology.h"
#include "routing/eigrp/interface/EigrpInterface.h"
#include "routing/eigrp/rtp/Neighbor.h"
#include "routing/eigrp/topology/DualEngine.h"
#include "routing/eigrp/topology/TopologyTable.h"

namespace show::eigrp
{
// PATH

PathOrigin PathStat::path_origin() const
{
    return route.routeInfo.routeType == routing::eigrp::RouteType::CONNECTED ? PathOrigin::CONNECTED : PathOrigin::LEARNED;
}

uint64_t PathStat::path_fd() const { return route.routeInfo.feasibleDistance; }
uint64_t PathStat::path_rd() const { return route.routeInfo.reportedDistance; }
interface::InterfaceKey PathStat::path_interface() const { return route.routeInfo.originInterface; }

// PREFIX

types::IPPrefix PrefixStat::topology_prefix() const { return entry.prefix; }

TopoState PrefixStat::topology_state() const
{
    return entry.state == routing::eigrp::TopologyEntry::State::ACTIVE ? TopoState::ACTIVE : TopoState::PASSIVE;
}

uint32_t PrefixStat::topology_successors() const { return static_cast<uint32_t>(entry.successors.size()); }

uint64_t PrefixStat::topology_fd() const
{
    return entry.bestFD == std::numeric_limits<uint64_t>::max() ? 0 : entry.bestFD;
}

std::vector<PathStat> PrefixStat::paths() const
{
    // Sorted by feasible distance before the rows are built, as a row holds references and cannot be reassigned.
    std::vector<std::pair<const types::IPAddress*, const routing::eigrp::RouteInfo*>> listed;
    for (const auto& [source, info] : entry.routesBySource)
        if (info.isSuccessor || info.isFeasibleSuccessor) listed.emplace_back(&source, &info);
    std::ranges::sort(listed, {}, [](const auto& p) { return p.second->routeInfo.feasibleDistance; });

    std::vector<PathStat> out;
    out.reserve(listed.size());
    for (const auto& [source, info] : listed) out.emplace_back(*source, *info);
    return out;
}

// NEIGHBOR

types::IPAddress Neighbor::neighbor_address() const { return owner.ipAddress; }
interface::InterfaceKey Neighbor::neighbor_interface() const { return owner.getIface().interfaceKey; }
uint32_t Neighbor::neighbor_hold() const { return owner.holdTime.load(std::memory_order_relaxed); }
uint32_t Neighbor::neighbor_srtt() const { return static_cast<uint32_t>(owner.srtt.load(std::memory_order_relaxed) * 1000.0); }
uint32_t Neighbor::neighbor_rto() const { return static_cast<uint32_t>(owner.rto.load(std::memory_order_relaxed) * 1000.0); }
uint32_t Neighbor::neighbor_queue_count() const { return static_cast<uint32_t>(owner.reliableQueue.size()); }
uint32_t Neighbor::neighbor_sequence() const { return owner.lastSeqRecv.load(std::memory_order_relaxed); }

// INTERFACE

interface::InterfaceKey Interface::if_name() const { return owner.interfaceKey; }
uint32_t Interface::if_peers() const { return static_cast<uint32_t>(owner.upNeighbors.size()); }

uint32_t Interface::if_srtt() const
{
    if (owner.upNeighbors.empty()) return 0;
    double totalMs = 0;
    for (const routing::eigrp::Neighbor* n : owner.upNeighbors) totalMs += n->srtt.load(std::memory_order_relaxed) * 1000.0;
    return static_cast<uint32_t>(totalMs / owner.upNeighbors.size());
}

// PROCESS

std::string Eigrp::vrf() const { return ::show::vrfLabel(owner.routingInstance ? owner.routingInstance->getName() : std::string{}); }
types::IPv4Address Eigrp::router_id() const { return owner.routerID(); }

StatRefs<Neighbor> Eigrp::neighbors() const
{
    StatRefs<Neighbor> view;
    for (const auto& [key, reg] : registry().get<&config::EigrpRegistry::AF_INTERFACE>().get())
    {
        const auto* iface = reg ? utils::Any::cast<routing::eigrp::EigrpInterface*>(reg->context()) : nullptr;
        if (!iface) continue;
        for (const routing::eigrp::Neighbor* n : iface->upNeighbors)
            view.push_back(n->stat);
    }
    view.sort([](const Neighbor* a, const Neighbor* b) { return a->neighbor_handle > b->neighbor_handle; });
    return view;
}

std::vector<PrefixStat> Eigrp::topology() const
{
    // Sorted by prefix before the rows are built, as a row holds a reference and cannot be reassigned.
    std::vector<const routing::eigrp::TopologyEntry*> entries;
    for (const auto& [prefix, entry] : owner.getTopology().dual.topologyTable.entries()) entries.push_back(&entry);
    std::ranges::sort(entries, [](const auto* a, const auto* b) { return a->prefix < b->prefix; });

    std::vector<PrefixStat> out;
    out.reserve(entries.size());
    for (const auto* e : entries) out.emplace_back(*e);
    return out;
}
}
