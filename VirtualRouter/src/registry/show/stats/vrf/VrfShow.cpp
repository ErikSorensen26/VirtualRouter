// VrfShow.cpp

#include "registry/show/stats/vrf/VrfShow.h"
#include "registry/show/data/Binding.hpp"

#include <algorithm>

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"
#include "types/IPAddress.h"

namespace show::vrf
{
std::string Vrf::vrf_name() const { return ::show::vrfLabel(owner.getName()); }

std::string Vrf::vrf_protocols() const
{
    std::string out;
    for (types::AddressFamily af : owner.enabledAddressFamilies)
    {
        if (af == types::AddressFamily::IPv4) out += out.empty() ? "ipv4" : ",ipv4";
        else if (af == types::AddressFamily::IPv6) out += out.empty() ? "ipv6" : ",ipv6";
    }
    return out;
}

std::vector<interface::InterfaceKey> Vrf::interfaceNames() const
{
    std::vector<interface::InterfaceKey> keys;
    for (const auto& [key, reg] : owner.getGlobal().getConfigs().get<&config::GlobalRegistry::INTERFACE>())
        if (auto* const iface = reg ? utils::Any::cast<interface::Interface*>(reg->context()) : nullptr; iface && iface->getVRF() == &owner)
            keys.push_back(iface->configs.key);
    std::ranges::sort(keys, {}, &interface::InterfaceKey::toString);
    return keys;
}

interface::InterfaceKey Vrf::vrf_interface() const
{
    const std::vector<interface::InterfaceKey> keys = interfaceNames();
    return keys.empty() ? interface::InterfaceKey{} : keys.front();
}

std::string Vrf::vrf_extra_interfaces() const
{
    const std::vector<interface::InterfaceKey> keys = interfaceNames();
    std::string out;
    for (size_t i = 1; i < keys.size(); ++i)
        out += (out.empty() ? "" : "\n") + keys[i].toString();
    return out;
}
}

show::ShowContext show::vrf::Vrf::showContext() { return show::contextOf(*this); }
