// VersionShow.cpp

#include "VersionShow.h"

#include <algorithm>
#include <string>

#include "core/Global.h"
#include "interface/configs/InterfaceType.hpp"

DEFINE_PROP_FETCHER(show::version, hostname, global)
{
    return global.getHostname();
}

DEFINE_PARENT_FETCHER(show::version, hardware, global)
{
    return global.hwManager;
}

DEFINE_PROP_FETCHER(show::version, hardware, global)
{
    return global.hwManager.getPhysicalInterfaces().empty() ? "no physical interfaces" : "physical interfaces";
}

DEFINE_PROP_FETCHER(show::version, port_total, hw)
{
    size_t total = 0;
    for (const auto& [type, ports] : hw.getPhysicalInterfaces()) total += ports.size();
    return std::to_string(total);
}

// Sorted by type so get_port_type and parent_port_type line up item for item.
DEFINE_PARENT_FETCHER(show::version, port_type, hw)
{
    std::vector<show::version::PortGroup*> groups;
    for (const auto& group : hw.getPhysicalInterfaces()) groups.push_back(&group);
    std::ranges::sort(groups, {}, [](show::version::PortGroup* g) { return g->first; });
    return groups;
}

DEFINE_PROP_FETCHER(show::version, port_type, hw)
{
    std::vector<std::string> names;
    for (show::version::PortGroup* group : show::version::parent_port_type(hw))
        names.push_back(interface::getInterfaceType(group->first));
    return names;
}

DEFINE_PROP_FETCHER(show::version, port_count, group)
{
    return std::to_string(group.second.size());
}

DEFINE_PROP_FETCHER(show::version, ifindex, group)
{
    std::vector<std::string> indices;
    for (uint32_t index : group.second) indices.push_back(std::to_string(index));
    return indices;
}
