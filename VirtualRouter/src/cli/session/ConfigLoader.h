/**
 * @file ConfigLoader.h
 * @brief Startup-configuration loader: executes config lines through the executor
 *        bound to the global config registry.
 * @ingroup CLI_RUNTIME
 */

#ifndef CONFIG_LOADER_HPP
#define CONFIG_LOADER_HPP

#include <memory>
#include <string>
#include <vector>

#include "cli/terminal/ConsoleController.hpp"

namespace cli
{
class CliEngine;
class CliSession;

/**
 * @brief Applies a startup configuration by executing each command line
 *        through the executor bound to the global config registry.
 *
 * Loading runs before any interactive session exists. A dedicated,
 * non-interactive @ref CliSession is created; its executor -- the "global
 * executor" -- is the same machinery an interactive user drives, and its
 * context is assigned from `Global`'s config registry at construction, so
 * every command writes into the running configuration. Mode transitions
 * (`interface`, `router`, `exit`) work exactly as typed.
 *
 * ## Failure Model
 * Loading stops at the first line the executor refuses. The offending line is
 * kept in @ref lastError. Blank lines and `!` comment lines are skipped, and
 * a config file that is empty (or a leftover `{}` JSON placeholder) is a
 * no-op.
 */
class ConfigLoader
{
public:
    explicit ConfigLoader(CliEngine& engine);
    ~ConfigLoader();

    ConfigLoader(const ConfigLoader&) = delete;
    ConfigLoader& operator=(const ConfigLoader&) = delete;

    /// Loads engine.global's startup config file; a missing/empty file is a no-op.
    bool load();

    /// Loads a config file at @p path; false if the file cannot be read.
    bool loadFile(const std::string& path);

    /// Loads config text directly (tests / in-memory configs).
    bool loadText(const std::string& text);

    /// Loads engine.global's startup config file, keeping going past refusing lines.
    bool loadCollecting(std::vector<std::string>& failed);

    /// Like @ref loadText, but keeps going past refusing lines instead of aborting.
    bool loadTextCollecting(const std::string& text, std::vector<std::string>& failed);

    /// Human-readable description of the first failing line, if any.
    const std::string& lastError() const { return error; }

private:
    bool executeLine(std::string& line);

    CliEngine& engine;
    ConsoleController console;   ///< Output sink for the loader's session; unused during load.
    std::unique_ptr<CliSession> session;
    std::string error;
};
} // namespace cli

#endif // CONFIG_LOADER_HPP
