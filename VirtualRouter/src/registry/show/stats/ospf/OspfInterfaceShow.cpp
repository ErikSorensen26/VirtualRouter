// OspfInterfaceShow.cpp

#include "registry/show/stats/ospf/OspfInterfaceShow.h"

#include "interface/Interface.h"
#include "routing/ospf/interface/OspfInterface.h"
#include "routing/ospf/interface/OspfInterfaceBase.h"

namespace show::ospf
{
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
}
