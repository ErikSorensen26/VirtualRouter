// OspfNeighborShow.cpp

#include "registry/show/stats/ospf/OspfNeighborShow.h"

#include "interface/Interface.h"
#include "routing/ospf/interface/OspfInterfaceBase.h"
#include "routing/ospf/neighbor/Neighbor.h"

namespace show::ospf
{
types::IPAddress Neighbor::neighbor_address() const { return owner.ipAddress; }
types::IPv4Address Neighbor::neighbor_router_id() const { return owner.routerID; }
types::IPv4Address Neighbor::neighbor_area() const { return owner.getIface().getAreaId(); }

std::string Neighbor::neighbor_interface() const
{
    // A virtual link has no interface of its own, even though its packets use the transit interface.
    const interface::Interface* tx = owner.getIface().getTransmitInterface();
    return tx && !owner.getIface().isVirtualLink() ? tx->configs.key.toString() : std::string("virtual-link");
}

uint32_t Neighbor::neighbor_mtu() const { return owner.mtu; }

std::string Neighbor::neighbor_state() const { return utils::enumText(owner.getState()); }

// routing::ospf::Neighbor::Role declares the same members in the same order.
Role Neighbor::neighbor_role() const { return static_cast<Role>(owner.getRole()); }
uint8_t Neighbor::neighbor_priority() const { return owner.priority.load(std::memory_order_relaxed); }
types::IPv4Address Neighbor::neighbor_dr() const { return owner.dr.load(std::memory_order_relaxed); }
types::IPv4Address Neighbor::neighbor_bdr() const { return owner.bdr.load(std::memory_order_relaxed); }
}
