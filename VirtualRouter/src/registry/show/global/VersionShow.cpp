// VersionShow.cpp

#include "VersionShow.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

#include "core/Global.h"
#include "interface/configs/InterfaceType.hpp"

namespace show::version
{
std::vector<PackageStat> Stat::packages() const
{
    std::error_code ec;
    PackageStat self;
    self.name = "VirtualRouter";
    self.version = "development";
    self.status = "Active";
    self.active = "true";
    self.role = "Combined";
    self.file = std::filesystem::read_symlink("/proc/self/exe", ec).string();
    self.location = registry().getHostname();
    self.built = __DATE__ " " __TIME__;

    std::vector<PackageStat> out;
    out.push_back(std::move(self));
    return out;
}

std::string Stat::hostname() const
{
    return registry().getHostname();
}

std::string Stat::hardware() const
{
    return registry().hwManager.getPhysicalInterfaces().empty() ? "no physical interfaces" : "physical interfaces";
}

uint32_t Stat::port_total() const
{
    uint32_t total = 0;
    for (const auto& [type, ports] : registry().hwManager.getPhysicalInterfaces()) total += ports.size();
    return total;
}

// Sorted by type, since the hardware manager keeps its ports in an unordered map.
std::vector<PortStat> Stat::port_type() const
{
    std::vector<PortStat> out;
    for (const auto& [type, ports] : registry().hwManager.getPhysicalInterfaces())
        out.emplace_back(interface::getInterfaceType(type), static_cast<uint32_t>(ports.size()));
    std::ranges::sort(out, {}, &PortStat::port_name);
    return out;
}
}
