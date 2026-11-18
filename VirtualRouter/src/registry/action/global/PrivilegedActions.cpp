// PrivilegedActions.cpp

#include "PrivilegedActions.h"

#include <arpa/inet.h>
#include <cctype>
#include <optional>
#include <initializer_list>
#include <cstddef>
#include <sstream>
#include <string>
#include <string_view>

#include "cli/session/CliSession.h"
#include "cli/session/CliEngine.h"
#include "cli/session/CliUtils.h"
#include "core/Global.h"
#include "registry/show/global/ArpShow.h"
#include "registry/show/global/InterfaceShow.h"
#include "registry/show/global/RouteShow.h"
#include "registry/show/global/SystemShow.h"
#include "registry/serializer/RunningConfig.h"
#include "registry/config/global/GlobalRegistry.h"

namespace
{
std::string runningConfigText(cli::Context& ctx)
{
    cli::CliEngine& engine = ctx.terminal.engine;
    return config::serializer::renderRunningConfig(engine.getCommandPathIndex(), engine.global.getConfigs());
}

// The words typed after the first @p skip of the line, which is how many a command's own name takes (`show ip route` is three).
std::vector<std::string> wordsAfter(const std::vector<std::string>& typed, size_t skip)
{
    return typed.size() > skip ? std::vector<std::string>(typed.begin() + static_cast<std::ptrdiff_t>(skip), typed.end()) : std::vector<std::string>{};
}

// The one candidate @p word abbreviates, or empty when it abbreviates none or several.
std::string expand(const std::string& word, std::initializer_list<const char*> candidates)
{
    std::string lower;
    for (char c : word) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string found;
    for (const char* candidate : candidates)
    {
        const std::string name = candidate;
        if (lower.empty() || name.compare(0, lower.size(), lower) != 0) continue;
        if (!found.empty()) return {};
        found = name;
    }
    return found;
}

// A show the router has no answer for says so, instead of printing its parent's output under a qualifier it ignored.
void unsupported(cli::Context& ctx, const std::vector<std::string>& typed)
{
    std::string line;
    for (const std::string& w : typed) line += (line.empty() ? "" : " ") + w;
    ctx.terminal.showUnavailable = true;
    ctx.terminal.controller.print("\r\n% '" + line + "' is not supported by this router\r\n");
}

// The `interface` block of @p config that @p which names, with its indented lines; empty when there is none.
std::string interfaceBlock(const std::string& config, const interface::InterfaceKey& which)
{
    std::istringstream in(config);
    std::string line, out;
    bool inside = false;
    while (std::getline(in, line))
    {
        const bool indented = !line.empty() && (line[0] == ' ' || line[0] == '\t');
        if (!indented)
        {
            // A block header is the interface's own pair: the type and the number, read as the key is.
            std::istringstream header(line.rfind("interface ", 0) == 0 ? line.substr(10) : std::string{});
            std::string type, number;
            interface::InterfaceKey key{};
            header >> type >> number;
            inside = cli::utils::extractInterfaceId(type, number, key) && key == which;
        }
        if (inside) out += line + "\n";
    }
    return out;
}

std::string toTerminalText(const std::string& configText)
{
    std::string_view text = configText;
    while (text.ends_with('\n'))
        text.remove_suffix(1);

    std::string out = "\r\n";
    out.reserve(out.size() + text.size());
    for (char c : text)
    {
        if (c == '\n')
            out += "\r\n";
        else
            out += c;
    }
    return out;
}
}

DEFINE_ACTION(PrivExec, SHOW_RUNNING_CONFIG, ctx, key)
{
    const auto& typed = ctx.terminal.typedWords;
    const auto rest = wordsAfter(typed, 2);
    std::string text = runningConfigText(ctx);

    if (rest.empty() || (rest.size() == 1 && !expand(rest[0], {"brief", "full"}).empty())) {}
    else if (expand(rest[0], {"interface"}) == "interface" && key.getId() != 0)
        text = interfaceBlock(text, key);
    else return unsupported(ctx, typed);

    // The text starts with a line break that is not a line of output, so the filter sees only what follows it.
    ctx.terminal.controller.print("\r\n" + action::filterOutput(ctx, toTerminalText(text).substr(2)));
}

DEFINE_ACTION(PrivExec, WRITE_TERMINAL, ctx)
{
    ctx.terminal.controller.print(toTerminalText(runningConfigText(ctx)));
}

DEFINE_ACTION(PrivExec, WRITE_MEMORY, ctx)
{
    core::Global& global = ctx.terminal.engine.global;

    const bool ok = global.getFileSystem().writeFile(
        global.getStartupFiles().routerConfigFile, runningConfigText(ctx));

    ctx.terminal.controller.print(ok ? "Building configuration...\r\n[OK]\r\n"
                                      : "Building configuration...\r\n% Write failed\r\n");
}

DEFINE_ACTION(PrivExec, WRITE_ERASE, ctx)
{
    core::Global& global = ctx.terminal.engine.global;

    global.getFileSystem().removeFile(global.getStartupFiles().routerConfigFile);

    ctx.terminal.controller.print(
        "Erasing the nvram filesystem will remove all configuration files! Continue? [confirm]\r\n"
        "[OK]\r\nErase of nvram: complete\r\n");
}

// These stats are built here, per command, rather than held by Global; see show::interfaces::Stat.
DEFINE_ACTION(PrivExec, SHOW_ARP, ctx, key)
{
    // `show arp [<type> <n>]` and `show ip arp [<type> <n>]`.
    const auto& typed = ctx.terminal.typedWords;
    const bool viaIp = typed.size() > 1 && expand(typed[1], {"ip"}) == "ip";
    const auto rest = wordsAfter(typed, viaIp ? 3 : 2);

    if (rest.empty()) {}
    else if (rest.size() == 2 && key.getId() != 0) {}
    else return unsupported(ctx, typed);

    show::arp::Stat stat(ctx.terminal.engine.global, key);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_ARP_FORMAT(), values, {});
}

DEFINE_ACTION(PrivExec, SHOW_IP_INTERFACE_BRIEF, ctx, key)
{
    show::interfaces::Stat stat(ctx.terminal.engine.global, key);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IP_INTERFACE_BRIEF_FORMAT(), values, {});
}

DEFINE_ACTION(PrivExec, SHOW_INTERFACES, ctx, key)
{
    const auto& typed = ctx.terminal.typedWords;
    const auto rest = wordsAfter(typed, 2);
    std::string_view format = action::PrivExecHandlers::SHOW_INTERFACES_FORMAT();

    if (rest.empty()) {}
    else if (rest.size() == 1 && expand(rest[0], {"description"}) == "description")
        format = "interfaces-description";
    else if (rest.size() == 2 && key.getId() != 0) {}
    else return unsupported(ctx, typed);

    show::interfaces::Stat stat(ctx.terminal.engine.global, key);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, format, values, {});
}

// `show ip route [<protocol> [<id>] | summary | <address>]`; anything else under `route` is not served.
DEFINE_ACTION(PrivExec, SHOW_IP_ROUTE, ctx, words)
{
    const auto& typed = ctx.terminal.typedWords;
    const auto rest = wordsAfter(typed, 3);

    std::optional<std::string> only;
    std::optional<uint32_t> address;
    if (rest.empty()) {}
    else if (const std::string family = expand(rest[0], {"connected", "static", "ospf", "eigrp", "bgp", "rip"});
             !family.empty() && rest.size() <= 2)
        only = family;
    else if (expand(rest[0], {"summary"}) == "summary" && rest.size() == 1)
        return action::PrivExecHandlers::SHOW_IP_ROUTE_SUMMARY_FN(ctx, words);
    else if (in_addr parsed{}; rest.size() == 1 && inet_pton(AF_INET, rest[0].c_str(), &parsed) == 1)
        address = ntohl(parsed.s_addr);
    else return unsupported(ctx, typed);

    show::route::Stat stat(ctx.terminal.engine.global, only, address);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IP_ROUTE_FORMAT(), values, std::span<const uint32_t>{words});
}

DEFINE_ACTION(PrivExec, SHOW_CLOCK, ctx, words)
{
    // `show clock detail` would add where the time came from, which this router has no answer to.
    if (!wordsAfter(ctx.terminal.typedWords, 2).empty()) return unsupported(ctx, ctx.terminal.typedWords);

    show::clock::Stat stat(ctx.terminal.engine.global);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_CLOCK_FORMAT(), values, std::span<const uint32_t>{words});
}

DEFINE_ACTION(PrivExec, SHOW_IPV6_INTERFACE_BRIEF, ctx, words)
{
    show::ipv6::Stat stat(ctx.terminal.engine.global);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IPV6_INTERFACE_BRIEF_FORMAT(), values, std::span<const uint32_t>{words});
}

DEFINE_ACTION(PrivExec, SHOW_VRF, ctx, words)
{
    show::vrf::Stat stat(ctx.terminal.engine.global);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_VRF_FORMAT(), values, std::span<const uint32_t>{words});
}

DEFINE_ACTION(PrivExec, SHOW_IPV6_ROUTE, ctx, words)
{
    // Only the whole table: the address, `multicast` and protocol views under `route` are not served.
    if (!wordsAfter(ctx.terminal.typedWords, 3).empty()) return unsupported(ctx, ctx.terminal.typedWords);

    show::route6::Stat stat(ctx.terminal.engine.global);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IPV6_ROUTE_FORMAT(), values, std::span<const uint32_t>{words});
}

DEFINE_ACTION(PrivExec, SHOW_IP_ROUTE_SUMMARY, ctx, words)
{
    show::routesummary::Stat stat(ctx.terminal.engine.global);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IP_ROUTE_SUMMARY_FORMAT(), values, std::span<const uint32_t>{words});
}

// `show ip interface [brief | <type> <n>]`; `brief` sits under the same node, and the executor runs this action for it too.
DEFINE_ACTION(PrivExec, SHOW_IP_INTERFACE, ctx, key)
{
    const auto& typed = ctx.terminal.typedWords;
    const auto rest = wordsAfter(typed, 3);

    if (rest.empty()) {}
    else if (rest.size() == 1 && expand(rest[0], {"brief"}) == "brief")
        return action::PrivExecHandlers::SHOW_IP_INTERFACE_BRIEF_FN(ctx, key);
    else if (rest.size() == 2 && key.getId() != 0) {}
    else return unsupported(ctx, typed);

    show::interfaces::Stat stat(ctx.terminal.engine.global, key);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IP_INTERFACE_FORMAT(), values, {});
}

// `show ip dhcp binding`; the address, `assigned`, `remembered` and `vrf` views are not served.
DEFINE_ACTION(PrivExec, SHOW_IP_DHCP_BINDING, ctx, words)
{
    if (!wordsAfter(ctx.terminal.typedWords, 4).empty()) return unsupported(ctx, ctx.terminal.typedWords);

    show::dhcp::Stat stat(ctx.terminal.engine.global, ctx.terminal.engine.global.getDhcpServer());
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IP_DHCP_BINDING_FORMAT(), values, std::span<const uint32_t>{words});
}

// The file `write memory` saves; a `{}` placeholder or no file at all is no saved configuration.
DEFINE_ACTION(PrivExec, SHOW_STARTUP_CONFIG, ctx)
{
    const auto& typed = ctx.terminal.typedWords;
    if (!wordsAfter(typed, 2).empty()) return unsupported(ctx, typed);

    core::Global& global = ctx.terminal.engine.global;
    std::string content;
    const bool read = global.getFileSystem().readFile(global.getStartupFiles().routerConfigFile, content);
    const auto first = content.find_first_not_of(" \t\r\n");
    if (!read || first == std::string::npos || content.compare(first, 2, "{}") == 0)
    {
        ctx.terminal.controller.print("\r\nstartup-config is not present\r\n");
        return;
    }
    ctx.terminal.controller.print("\r\n" + action::filterOutput(ctx, toTerminalText(content).substr(2)));
}

// `show ip prefix-list [<name>]`; `detail` and `summary` are other views of the same lists that are not served.
DEFINE_ACTION(PrivExec, SHOW_IP_PREFIX_LIST, ctx, words)
{
    const auto& typed = ctx.terminal.typedWords;
    const auto rest = wordsAfter(typed, 3);

    std::string only;
    if (rest.empty()) {}
    else if (rest.size() == 1 && expand(rest[0], {"detail", "summary"}).empty()) only = rest[0];
    else return unsupported(ctx, typed);

    show::prefixlist::Stat stat(ctx.terminal.engine.global, only);
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_IP_PREFIX_LIST_FORMAT(), values, std::span<const uint32_t>{words});
}

// The lines typed at this session's terminal; a batch or REST session has none. `all` would add other sessions'.
DEFINE_ACTION(PrivExec, SHOW_HISTORY, ctx, words)
{
    if (!wordsAfter(ctx.terminal.typedWords, 2).empty()) return unsupported(ctx, ctx.terminal.typedWords);

    show::history::Stat stat(ctx.terminal.engine.global, ctx.terminal.getHistory());
    show::ShowContext values = show::ShowContext::ofStat(stat);
    action::runShow(ctx, action::PrivExecHandlers::SHOW_HISTORY_FORMAT(), values, std::span<const uint32_t>{words});
}
