// RunningConfigShow.cpp

#include "registry/show/stats/runningconfig/RunningConfigShow.h"

#include <cctype>
#include <sstream>

#include "cli/session/CliEngine.h"
#include "core/Global.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/serializer/RunningConfig.h"

namespace show::runningconfig
{
namespace
{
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

std::vector<RunningLine> runningLines(core::Global& global, config::GlobalRegistry& registry, const std::string* interfaceName)
{
    if (!global.engine) return {};
    std::vector<RunningLine> lines = linesOf<RunningLine>(
        config::serializer::renderRunningConfig(global.engine->getCommandPathIndex(), registry));
    if (!interfaceName) return lines;

    // One interface: its `interface <name>` line and the indented lines under it, up to the next line at the margin.
    const auto lower = [](std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    const std::string header = lower("interface " + *interfaceName);
    std::vector<RunningLine> block;
    bool inside = false;
    for (RunningLine& line : lines)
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

std::vector<StartupLine> startupLines(core::Global& global) { return linesOf<StartupLine>(savedText(global)); }

bool startupAbsent(core::Global& global) { return savedText(global).empty(); }
}
