// SystemShow.cpp

#include <cctype>
#include "SystemShow.h"

#include <algorithm>
#include <ctime>
#include <mutex>
#include <sstream>
#include <tuple>

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "interface/Interface.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"
#include "registry/config/policy/PrefixListRegistry.h"
#include "registry/serializer/RunningConfig.h"
#include "registry/show/global/GlobalShow.h"
#include "cli/session/CliEngine.h"
#include "services/dhcp/dhcpv4/DhcpServer.h"
#include "services/dhcp/dhcpv4/IPv4LeaseManager.h"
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

namespace show::dhcp
{
std::vector<BindingStat> Stat::bindings() const
{
    // The server's scopes are read now, under its lock; with no server, the lease stores this stat was given.
    std::vector<const services::dhcp::IPv4LeaseManager*> stores = scopes;
    if (server)
    {
        stores.clear();
        std::lock_guard<std::mutex> lock(server->serverMutex);
        for (const auto& [name, network] : server->networks)
            if (network && network->leaseManager) stores.push_back(network->leaseManager);
    }

    // Collected and sorted by address before the rows are built, as a row's fields are const.
    struct Lease { types::IPv4Address address; std::string clientId; std::string ends; };
    std::vector<Lease> leases;
    const std::time_t now = std::time(nullptr);
    for (const services::dhcp::IPv4LeaseManager* store : stores)
    {
        for (const auto& lease : store->snapshot())
        {
            const std::time_t ends = now + lease.secondsLeft;
            std::tm parts{};
            gmtime_r(&ends, &parts);
            char buf[32];
            std::strftime(buf, sizeof(buf), "%b %d %Y %I:%M %p", &parts);
            leases.push_back({types::IPv4Address(lease.ip), lease.clientId, buf});
        }
    }
    std::ranges::sort(leases, [](const Lease& a, const Lease& b) { return a.address.addr < b.address.addr; });

    std::vector<BindingStat> rows;
    rows.reserve(leases.size());
    for (Lease& l : leases) rows.emplace_back(l.address, std::move(l.clientId), std::move(l.ends));
    return rows;
}
}

namespace show::global
{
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

// The text split into lines.
template <typename Line>
std::vector<Line> linesOf(const std::string& text)
{
    std::vector<Line> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.emplace_back(std::move(line));
    }
    return out;
}

// The saved file's text; empty when nothing was saved: no file, or the `{}` placeholder.
std::string savedText(core::Global& global)
{
    std::string content;
    const bool read = global.getFileSystem().readFile(global.getStartupFiles().routerConfigFile, content);
    const auto first = content.find_first_not_of(" \t\r\n");
    if (!read || first == std::string::npos || content.compare(first, 2, "{}") == 0) return {};
    return content;
}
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

std::vector<prefixlist::ListStat> Global::prefix_lists(const std::string* only) const
{
    using List = config::PrefixListRegistry<types::IPv4Prefix>;

    std::vector<std::pair<std::string, std::vector<prefixlist::EntryStat>>> lists;
    for (const auto& [name, list] : registry().get<&config::GlobalRegistry::IP_PREFIX_LIST>().get())
    {
        if (!list || (only && name != *only)) continue;

        // Collected and sorted by sequence before the rows are built, as a row's fields are const.
        struct Raw { uint32_t sequence; prefixlist::Action action; types::IPPrefix prefix; uint8_t ge; uint8_t le; };
        std::vector<Raw> raw;
        const auto collect = [&](prefixlist::Action action, const auto& field) {
            field.readEach([&](const auto& entry) {
                raw.push_back({std::get<0>(entry), action, types::IPPrefix(std::get<1>(entry).value), std::get<2>(entry).value, std::get<3>(entry).value});
            });
        };
        collect(prefixlist::Action::PERMIT, list->template get<&List::PERMIT>());
        collect(prefixlist::Action::DENY, list->template get<&List::DENY>());
        std::ranges::sort(raw, {}, &Raw::sequence);

        std::vector<prefixlist::EntryStat> entries;
        entries.reserve(raw.size());
        for (const Raw& r : raw) entries.emplace_back(r.sequence, r.action, r.prefix, r.ge, r.le);
        lists.emplace_back(name, std::move(entries));
    }

    // Sorted by name before the rows are built, as a row's fields are const.
    std::ranges::sort(lists, {}, &std::pair<std::string, std::vector<prefixlist::EntryStat>>::first);
    std::vector<prefixlist::ListStat> rows;
    rows.reserve(lists.size());
    for (auto& [name, entries] : lists) rows.emplace_back(name, std::move(entries));
    return rows;
}

std::vector<runningconfig::RunningLine> Global::running_config(const std::string* interfaceName) const
{
    core::Global& global = *travOwner(registry());
    if (!global.engine) return {};
    std::vector<runningconfig::RunningLine> lines = linesOf<runningconfig::RunningLine>(
        config::serializer::renderRunningConfig(global.engine->getCommandPathIndex(), registry()));
    if (!interfaceName) return lines;

    // One interface: its `interface <name>` line and the indented lines under it, up to the next line at the margin.
    const auto lower = [](std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    const std::string header = lower("interface " + *interfaceName);
    std::vector<runningconfig::RunningLine> block;
    bool inside = false;
    for (runningconfig::RunningLine& line : lines)
    {
        const std::string& text = line.running_line;
        if (!inside)
        {
            inside = lower(text) == header;
            if (inside) block.push_back(std::move(line));
            continue;
        }
        if (text.empty() || text.front() != ' ') break;
        block.push_back(std::move(line));
    }
    return block;
}

std::vector<runningconfig::StartupLine> Global::startup_config() const
{
    return linesOf<runningconfig::StartupLine>(savedText(*travOwner(registry())));
}

bool Global::startup_absent() const { return savedText(*travOwner(registry())).empty(); }
}
