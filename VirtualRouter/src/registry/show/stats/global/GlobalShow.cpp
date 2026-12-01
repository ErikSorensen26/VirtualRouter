// GlobalShow.cpp

#include "registry/show/stats/global/GlobalShow.h"
#include "registry/show/data/Binding.hpp"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include "utils/RCU.hpp"
#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/global/VrfRegistry.h"
#include "registry/config/router/BgpRegistry.h"
#include "registry/config/router/EigrpRegistry.h"
#include "registry/config/router/OspfRegistry.h"
#include "routing/bgp/BgpProcess.h"
#include "routing/eigrp/core/Eigrp.h"
#include "routing/ospf/OspfProcess.h"

namespace
{
// The wall clock now, in UTC.
std::tm nowParts()
{
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
    gmtime_r(&now, &parts);
    return parts;
}

// Lists the process of reg, then those of its address-family instances, which an OSPFv3 process keeps in two lists of its own.
void addOspf(std::vector<show::ProtocolStat>& rows, config::OspfRegistry& reg)
{
    if (auto* const process = utils::Any::cast<routing::ospf::OspfProcess*>(reg.context()))
        for (show::ProtocolStat& row : process->stat.protocols()) rows.push_back(std::move(row));

    for (const auto& [name, instance] : reg.get<&config::OspfRegistry::IPV4_INSTANCES>())
        if (instance) addOspf(rows, *instance);
    for (const auto& [name, instance] : reg.get<&config::OspfRegistry::IPV6_INSTANCES>())
        if (instance) addOspf(rows, *instance);
}
}

namespace show::global
{
std::vector<PackageStat> Global::packages() const
{
    std::error_code ec;
    std::vector<PackageStat> out;
    out.emplace_back("VirtualRouter", "development", "Active", true, "Combined",
                     std::filesystem::read_symlink("/proc/self/exe", ec).string(), travOwner(registry())->getHostname(),
                     __DATE__ " " __TIME__, std::string{});
    return out;
}

std::vector<ProtocolStat> Global::protocols() const
{
    std::vector<ProtocolStat> rows;

    for (const auto& [vrfName, vrfRegistry] : registry().get<&config::GlobalRegistry::VRF_CONFIGS>())
    {
        if (!vrfRegistry) continue;
        for (const auto& [id, process] : vrfRegistry->get<&config::VrfRegistry::ROUTER_OSPF>())
            if (process) addOspf(rows, *process);
    }
    for (const auto& [id, process] : registry().get<&config::GlobalRegistry::ROUTER_OSPFV3>())
        if (process) addOspf(rows, *process);

    for (const auto& [as, process] : registry().get<&config::GlobalRegistry::ROUTER_BGP>())
        if (auto* const bgp = process ? utils::Any::cast<routing::bgp::BgpProcess*>(process->context()) : nullptr)
            for (ProtocolStat& row : bgp->stat.protocols()) rows.push_back(std::move(row));

    for (const auto& [as, named] : registry().get<&config::GlobalRegistry::ROUTER_EIGRP>())
    {
        if (!named) continue;
        const auto addEigrp = [&rows](const auto& instances) {
            for (const auto& [name, instance] : instances)
                if (auto* const eigrp = instance ? utils::Any::cast<routing::eigrp::Eigrp*>(instance->context()) : nullptr)
                    for (ProtocolStat& row : eigrp->stat.protocols()) rows.push_back(std::move(row));
        };
        addEigrp(named->get<&config::EigrpNamedRegistry::V4_INSTANCES>());
        addEigrp(named->get<&config::EigrpNamedRegistry::V6_INSTANCES>());
    }
    return rows;
}

std::string Global::hardware() const
{
    return travOwner(registry())->hwManager.getPhysicalInterfaces().empty() ? "no physical interfaces" : "physical interfaces";
}

uint32_t Global::port_total() const
{
    uint32_t total = 0;
    for (const auto& [type, ports] : travOwner(registry())->hwManager.getPhysicalInterfaces()) total += ports.size();
    return total;
}

// Sorted by type, since the hardware manager keeps its ports in an unordered map; sorted before the rows are built, as a row's fields are const.
std::vector<PortStat> Global::port_type() const
{
    std::vector<std::pair<std::string, uint32_t>> types;
    for (const auto& [type, ports] : travOwner(registry())->hwManager.getPhysicalInterfaces())
        types.emplace_back(interface::getInterfaceType(type), static_cast<uint32_t>(ports.size()));
    std::ranges::sort(types);

    std::vector<PortStat> out;
    out.reserve(types.size());
    for (auto& [name, count] : types) out.emplace_back(std::move(name), count);
    return out;
}

StatRefs<::show::interfaces::Interface> Global::interfaces(const std::string* interfaceName) const
{
    StatRefs<::show::interfaces::Interface> view;
    const interface::InterfaceKey wanted = interfaceName ? interface::InterfaceKey(std::string_view(*interfaceName)) : interface::InterfaceKey(0u);
    if (interfaceName && wanted.getId() == 0) return view;

    for (const auto& [key, reg] : registry().get<&config::GlobalRegistry::INTERFACE>())
    {
        auto* const iface = reg ? utils::Any::cast<interface::Interface*>(reg->context()) : nullptr;
        if (!iface || (interfaceName && !(iface->configs.key == wanted))) continue;
        view.push_back(iface->stat);
    }
    return view;
}

std::vector<::show::arp::Entry> Global::arp(const std::string* interfaceName) const
{
    std::vector<::show::arp::Entry> rows;
    const interface::InterfaceKey wanted = interfaceName ? interface::InterfaceKey(std::string_view(*interfaceName)) : interface::InterfaceKey(0u);
    if (interfaceName && wanted.getId() == 0) return rows;

    // Held across the walk and the sort, until every row has been built: a listed entry stays alive while it is read.
    utils::RCU::Guard guard;
    std::vector<const infrastructure::Arp::ArpCacheEntry*> found;
    for (const auto& [key, reg] : registry().get<&config::GlobalRegistry::INTERFACE>())
    {
        auto* const iface = reg ? utils::Any::cast<interface::Interface*>(reg->context()) : nullptr;
        if (!iface || (interfaceName && !(iface->configs.key == wanted))) continue;
        for (auto& [ip, slot] : iface->arp.cache())
            if (const auto* entry = slot.load(std::memory_order_acquire)) found.push_back(entry);
    }
    std::ranges::sort(found, [](const infrastructure::Arp::ArpCacheEntry* a, const infrastructure::Arp::ArpCacheEntry* b) {
        return a->address().addr < b->address().addr;
    });

    rows.reserve(found.size());
    for (const auto* entry : found) rows.emplace_back(entry);
    return rows;
}

uint32_t Global::time() const
{
    const std::tm parts = nowParts();
    return static_cast<uint32_t>(parts.tm_hour * 3600 + parts.tm_min * 60 + parts.tm_sec);
}

// tm_wday and tm_mon count from 0 in the same order the enums declare.
Weekday Global::weekday() const { return static_cast<Weekday>(nowParts().tm_wday); }
Month Global::month() const { return static_cast<Month>(nowParts().tm_mon); }
uint32_t Global::day() const { return static_cast<uint32_t>(nowParts().tm_mday); }
uint32_t Global::year() const { return static_cast<uint32_t>(nowParts().tm_year + 1900); }

StatRefs<vrf::Vrf> Global::vrfs() const
{
    StatRefs<vrf::Vrf> view;
    for (const auto& [name, reg] : registry().get<&config::GlobalRegistry::VRF_CONFIGS>())
        if (auto* const instance = reg ? utils::Any::cast<core::VirtualRouter*>(reg->context()) : nullptr)
            view.push_back(instance->stat);
    // The default VRF leads, the rest by name.
    view.sort([](const vrf::Vrf* a, const vrf::Vrf* b) {
        const std::string x = a->vrf_name(), y = b->vrf_name();
        return std::pair(x != "default", x) < std::pair(y != "default", y);
    });
    return view;
}

std::vector<prefixlist::ListStat> Global::prefix_lists(const std::string* only) const { return prefixlist::listsOf(registry(), only); }

std::vector<runningconfig::RunningLine> Global::running_config(const std::string* interfaceName) const
{
    return runningconfig::runningLines(*travOwner(registry()), registry(), interfaceName);
}

std::vector<runningconfig::StartupLine> Global::startup_config() const { return runningconfig::startupLines(*travOwner(registry())); }
bool Global::startup_absent() const { return runningconfig::startupAbsent(*travOwner(registry())); }

std::optional<types::IPAddress> Global::gateway() const
{
    core::VirtualRouter* vrf = travOwner(registry())->getRoutingInstance();
    return vrf ? route::gatewayOf(*vrf) : std::nullopt;
}

std::vector<route::NetworkStat> Global::networks(const types::IPv4Address* address) const
{
    core::VirtualRouter* vrf = travOwner(registry())->getRoutingInstance();
    if (!vrf) return {};
    return route::networksOf(*vrf, address);
}

std::vector<route6::RouteStat> Global::routes() const
{
    core::VirtualRouter* vrf = travOwner(registry())->getRoutingInstance();
    if (!vrf) return {};
    return route6::routesOf(*vrf);
}

std::vector<routesummary::SourceStat> Global::sources() const { return routesummary::summaryOf(*travOwner(registry())).sources; }
uint32_t Global::total_networks() const { return routesummary::summaryOf(*travOwner(registry())).networks; }
uint32_t Global::total_subnets() const { return routesummary::summaryOf(*travOwner(registry())).subnets; }
uint64_t Global::total_memory() const { return routesummary::summaryOf(*travOwner(registry())).memory; }
}

show::ShowContext show::global::Global::showContext() { return show::contextOf(*this); }
