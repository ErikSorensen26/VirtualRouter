// EigrpInterfaceShow.cpp

#include "registry/show/stats/eigrp/EigrpInterfaceShow.h"
#include "registry/show/data/Binding.hpp"

#include "routing/eigrp/interface/EigrpInterface.h"
#include "routing/eigrp/rtp/Neighbor.h"

namespace show::eigrp
{
interface::InterfaceKey Interface::if_name() const { return owner.interfaceKey; }
uint32_t Interface::if_peers() const { return static_cast<uint32_t>(owner.upNeighbors.size()); }

uint32_t Interface::if_srtt() const
{
    if (owner.upNeighbors.empty()) return 0;
    double totalMs = 0;
    for (const routing::eigrp::Neighbor* n : owner.upNeighbors) totalMs += n->srtt.load(std::memory_order_relaxed) * 1000.0;
    return static_cast<uint32_t>(totalMs / owner.upNeighbors.size());
}
}

show::ShowContext show::eigrp::Interface::showContext() { return show::contextOf(*this); }
