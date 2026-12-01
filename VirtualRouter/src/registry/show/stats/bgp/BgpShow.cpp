// BgpShow.cpp

#include "registry/show/stats/bgp/BgpShow.h"
#include "registry/show/data/Binding.hpp"

#include <algorithm>

#include "core/VirtualRouter.h"
#include "routing/bgp/BgpProcess.h"
#include "routing/bgp/BgpScope.h"
#include "routing/bgp/neighbor/Neighbor.h"
#include "routing/bgp/neighbor/NeighborTable.h"
#include "routing/bgp/session/Session.h"

namespace show::bgp
{
// NEIGHBOR

types::IPAddress Neighbor::neighbor_address() const { return owner.neighborAddress; }
std::string Neighbor::neighbor_vrf() const { return ::show::vrfLabel(owner.ntable.scope.routingInstance.getName()); }
types::IPv4Address Neighbor::neighbor_router_id() const { return owner.getRouterId(); }
LinkType Neighbor::neighbor_link_type() const { return owner.isEbgp() ? LinkType::EXTERNAL : LinkType::INTERNAL; }

// routing::bgp::FsmState declares the same states in the same order.
FsmState Neighbor::neighbor_state() const
{
    const routing::bgp::Session* session = owner.session;
    return session ? static_cast<FsmState>(session->getFsmState()) : FsmState::IDLE;
}

// PROCESS

types::IPv4Address Bgp::router_id() const { return owner.getRouterId(); }

StatRefs<Neighbor> Bgp::neighbors() const
{
    StatRefs<Neighbor> view;
    for (auto& [name, scope] : owner.scopes)
        scope.ntable.forEachNeighbor([&](const routing::bgp::Neighbor& nbr) {
            view.push_back(nbr.stat);
        });
    view.sort([](const Neighbor* a, const Neighbor* b) { return a->neighbor_address().toString() < b->neighbor_address().toString(); });
    return view;
}

std::string Bgp::vrfs() const
{
    std::vector<std::string> names;
    for (const auto& [name, scope] : owner.scopes) names.push_back(name);
    // The default VRF (stored as "") leads, the rest by name.
    std::ranges::sort(names);

    std::string out;
    for (const std::string& name : names)
    {
        if (!out.empty()) out += ", ";
        out += ::show::vrfLabel(name);
    }
    return out;
}
}

show::ShowContext show::bgp::Neighbor::showContext() { return show::contextOf(*this); }
show::ShowContext show::bgp::Bgp::showContext() { return show::contextOf(*this); }
