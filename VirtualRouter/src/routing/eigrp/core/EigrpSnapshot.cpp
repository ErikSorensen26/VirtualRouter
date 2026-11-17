// EigrpSnapshot.cpp
//
// The process side of EIGRP's topology snapshot; see registry/show/global/EigrpSnapshot.h for the structs it fills.
// Delete this file with that header and the lines tagged `snapshot` (Eigrp.h, Eigrp.cpp, EigrpShow.h) when the table is read some other way.

#include <algorithm>
#include <limits>

#include "Eigrp.h"
#include "eigrp/topology/TopologyTable.h"

namespace routing::eigrp
{
::show::eigrp::Topology Eigrp::snapshotTopology()
{
    ::show::eigrp::Topology out;
    scheduler.postAndWait([&] {
        out.router_id = types::IPv4Address(routerID());
        for (auto& [prefix, entry] : priv.topology.entries())
        {
            ::show::eigrp::PrefixStat row;
            row.topology_prefix = prefix;
            row.topology_state = entry.state == TopologyEntry::State::ACTIVE ? ::show::eigrp::TopoState::active : ::show::eigrp::TopoState::passive;
            row.topology_successors = static_cast<uint32_t>(entry.successors.size());
            row.topology_fd = entry.bestFD == std::numeric_limits<uint64_t>::max() ? 0 : entry.bestFD;

            // A successor or a feasible successor is a path the router would use; the rest is bookkeeping.
            for (const auto& [source, info] : entry.routesBySource)
            {
                if (!info.isSuccessor && !info.isFeasibleSuccessor) continue;
                ::show::eigrp::PathStat path;
                // A local prefix has no neighbor behind it: source 0.0.0.0, or :: (an IPv4-mapped zero is not isUnspecified()).
                const bool local = source.isIPv4() ? source.v4() == 0 : source.isUnspecified();
                path.path_origin = local ? ::show::eigrp::PathOrigin::connected : ::show::eigrp::PathOrigin::learned;
                path.path_via = source;
                path.path_fd = info.routeInfo.feasibleDistance;
                path.path_rd = info.routeInfo.reportedDistance;
                path.path_interface = info.routeInfo.originInterface;
                row.paths.push_back(std::move(path));
            }
            std::ranges::sort(row.paths, {}, &::show::eigrp::PathStat::path_fd);
            out.topology.push_back(std::move(row));
        }
        std::ranges::sort(out.topology, [](const ::show::eigrp::PrefixStat& a, const ::show::eigrp::PrefixStat& b) { return a.topology_prefix < b.topology_prefix; });
    });
    return out;
}
} // namespace routing::eigrp
