/**
 * @file RunningConfigShow.h
 * @brief The lines the running and startup configuration shows read.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_RUNNING_CONFIG_SHOW_H
#define SHOW_RUNNING_CONFIG_SHOW_H

#include <string>
#include <utility>
#include <vector>

#include "registry/show/data/Stat.hpp"

namespace config
{
struct GlobalRegistry;
}

namespace core
{
class Global;
}

namespace show::runningconfig
{
/// @brief One line of the running configuration.
struct RunningLine : StatBase<RunningLine>
{
    explicit RunningLine(std::string text) : running_line(std::move(text)) {}

    const std::string running_line;
};

/// @brief One line of the saved configuration.
struct StartupLine : StatBase<StartupLine>
{
    explicit StartupLine(std::string text) : startup_line(std::move(text)) {}

    const std::string startup_line;
};

/// @brief The running configuration line by line; with @p interfaceName, only that interface's block.
std::vector<RunningLine> runningLines(core::Global& global, config::GlobalRegistry& registry, const std::string* interfaceName);

/// @brief The saved configuration line by line; empty when nothing was saved.
std::vector<StartupLine> startupLines(core::Global& global);

/// @brief True when nothing was saved: no file, or the `{}` placeholder.
bool startupAbsent(core::Global& global);
}

#endif // SHOW_RUNNING_CONFIG_SHOW_H
