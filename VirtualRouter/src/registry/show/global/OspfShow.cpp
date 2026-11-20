// OspfShow.cpp

#include "OspfShow.h"

#include <array>
#include <string_view>

#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "routing/ospf/OspfProcess.h"
#include "routing/ospf/interface/OspfInterface.h"
#include "routing/ospf/interface/OspfInterfaceBase.h"
#include "routing/ospf/neighbor/Neighbor.h"

namespace show::ospf
{
namespace
{
// routing::ospf::Neighbor::State in declaration order, spelled as a show prints it.
constexpr std::array<std::string_view, 8> stateNames{"DOWN", "ATTEMPT", "INIT", "2WAY", "EXSTART", "EXCHANGE", "LOADING", "FULL"};
}

// NEIGHBOR

types::IPAddress Neighbor::neighbor_address() const { return owner.ipAddress; }
types::IPv4Address Neighbor::neighbor_router_id() const { return owner.routerID; }
types::IPv4Address Neighbor::neighbor_area() const { return owner.getIface().getAreaId(); }

interface::InterfaceKey Neighbor::neighbor_interface() const
{
    const interface::Interface* tx = owner.getIface().getTransmitInterface();
    return tx ? tx->configs.key : interface::InterfaceKey{};
}

uint32_t Neighbor::neighbor_mtu() const { return owner.mtu; }

std::string Neighbor::neighbor_state() const
{
    const auto s = static_cast<size_t>(owner.getState());
    return s < stateNames.size() ? std::string(stateNames[s]) : std::string{};
}

// routing::ospf::Neighbor::Role declares the same members in the same order.
Role Neighbor::neighbor_role() const { return static_cast<Role>(owner.getRole()); }
uint8_t Neighbor::neighbor_priority() const { return owner.priority.load(std::memory_order_relaxed); }
types::IPv4Address Neighbor::neighbor_dr() const { return owner.dr.load(std::memory_order_relaxed); }
types::IPv4Address Neighbor::neighbor_bdr() const { return owner.bdr.load(std::memory_order_relaxed); }

// INTERFACE

interface::InterfaceKey Interface::if_name() const
{
    const interface::Interface* tx = owner.getTransmitInterface();
    return tx ? tx->configs.key : interface::InterfaceKey{};
}

types::IPPrefix Interface::if_address() const { return owner.getTransmitAddress(); }
types::IPv4Address Interface::if_area() const { return owner.getAreaId(); }

// config::OspfNetworkType declares the same members in the same order.
NetworkType Interface::if_network_type() const { return static_cast<NetworkType>(owner.getNetworkType()); }

IfState Interface::if_state() const
{
    const config::OspfNetworkType net = owner.getNetworkType();
    if (net == config::OspfNetworkType::POINT_TO_POINT || net == config::OspfNetworkType::POINT_TO_MULTIPOINT ||
        net == config::OspfNetworkType::POINT_TO_MULTIPOINT_BROADCAST)
        return IfState::P2P;
    if (const auto* real = dynamic_cast<const routing::ospf::OspfInterface*>(&owner))
        return real->getIsDr() ? IfState::DR : real->getIsBdr() ? IfState::BDR : IfState::DROTHER;
    return IfState::DROTHER;
}

uint32_t Interface::if_cost() const { return owner.getCost(); }
uint8_t Interface::if_priority() const { return owner.getPriority(); }
uint32_t Interface::if_peers() const { return static_cast<uint32_t>(owner.ntable.size()); }

// PROCESS

types::AddressFamily Ospf::family() const { return owner.af; }
std::string Ospf::vrf() const { return ::show::vrfLabel(owner.routingInstance.getName()); }
uint32_t Ospf::process_id() const { return owner.procId; }
types::IPv4Address Ospf::router_id() const { return owner.getRouterId(); }

std::string Ospf::router_type() const
{
    const bool abr = owner.isABR();
    const bool asbr = owner.isASBR();
    if (abr && asbr) return "ABR and ASBR";
    if (abr) return "ABR";
    if (asbr) return "ASBR";
    return "internal";
}

std::vector<ospfdb::TypeStat> Ospf::areas() const
{
    std::vector<ospfdb::TypeStat> out;
    for (const auto& [key, child] : registry().get<&config::OspfRegistry::AREA_CONFIGS>().get())
    {
        auto* const owner = child ? travOwner(*child) : nullptr;
        if (!owner) continue;
        for (ospfdb::TypeStat& group : ::show::statOf(*owner).types()) out.push_back(std::move(group));
    }
    return out;
}

StatRefs<Interface> Ospf::interfaces() const
{
    StatRefs<Interface> view;
    owner.getIfaceMgr().forEach([&](routing::ospf::OspfInterfaceId, const routing::ospf::OspfInterfaceBase& iface) {
        if (iface.statRow) view.push_back(*iface.statRow);
    });
    view.sort([](const Interface* a, const Interface* b) { return a->if_name().getId() < b->if_name().getId(); });
    return view;
}

StatRefs<Neighbor> Ospf::neighbors() const
{
    StatRefs<Neighbor> view;
    owner.getIfaceMgr().forEach([&](routing::ospf::OspfInterfaceId, const routing::ospf::OspfInterfaceBase& iface) {
        iface.ntable.forEach([&](auto, const routing::ospf::Neighbor& nbr) {
            view.push_back(nbr.stat);
        });
    });
    view.sort([](const Neighbor* a, const Neighbor* b) { return a->neighbor_address().toString() < b->neighbor_address().toString(); });
    return view;
}
}
