// ConfigLoader.cpp

#include "ConfigLoader.h"

#include <cctype>
#include <sstream>
#include <string_view>

#include "CliSession.h"
#include "CliEngine.h"
#include "cli/terminal/ConsoleController.hpp"
#include <Global.h>

namespace
{
std::string trim(const std::string& s)
{
    size_t begin = 0;
    size_t end   = s.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(begin, end - begin);
}

// A startup/config file is, by definition, configuration. Its session is
// created at the unprivileged prompt, so the loader enters the privileged and
// global-configuration modes once before applying any line. Mode-entry lines
// that a hand-written file may still carry are redundant and skipped.
bool enterConfigMode(cli::CliSession& session)
{
    return session.run("enable") && session.run("configure terminal");
}

// Defers config-dependent work until the whole file has been applied.
struct LoadingGuard
{
    core::Global& global;
    explicit LoadingGuard(core::Global& g) : global(g) { global.setConfigLoading(true); }
    ~LoadingGuard() { global.setConfigLoading(false); global.finishConfigLoad(); }
};

bool isModeEntry(const std::string& line)
{
    std::string lowered = trim(line);
    for (char& c : lowered)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lowered == "enable" || lowered == "configure terminal" || lowered == "configure" || lowered == "conf t";
}
}

namespace cli
{
ConfigLoader::ConfigLoader(CliEngine& engine)
    : engine(engine), console()
{
    session = std::make_unique<CliSession>(engine, console, /*enableDebug=*/false,
                                           /*interactive=*/false);
}

ConfigLoader::~ConfigLoader() = default;

bool ConfigLoader::load()
{
    const std::string& path = engine.global.getStartupFiles().startupFile;
    if (path.empty()) return true;

    std::string content;
    if (!engine.global.getFileSystem().readFile(path, content))
        return true; // no startup config yet -- boot with defaults

    return loadText(content);
}

bool ConfigLoader::loadFile(const std::string& path)
{
    std::string content;
    if (!engine.global.getFileSystem().readFile(path, content))
    {
        error = "cannot read config file: " + path;
        return false;
    }
    return loadText(content);
}

bool ConfigLoader::loadText(const std::string& text)
{
    // A leftover `{}`/`[]`/`null` JSON placeholder means "no config".
    {
        const std::string bare = trim(text);
        if (bare.empty() || bare == "{}" || bare == "[]" || bare == "null")
            return true;
    }

    error.clear();

    // Defer work that depends on the complete file (e.g. creating OSPF
    // interfaces from `network` before a later `area ... nssa` line has been
    // read), then run it once the whole file is applied.
    LoadingGuard loadingGuard(engine.global);

    if (!enterConfigMode(*session))
    {
        error = "failed to enter configuration mode";
        return false;
    }

    std::istringstream iss(text);
    std::string line;
    size_t lineno = 0;
    while (std::getline(iss, line))
    {
        ++lineno;
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '!') continue; // '!' marks a comment line in this config syntax
        if (isModeEntry(trimmed)) continue;

        if (!executeLine(line))
        {
            error = "line " + std::to_string(lineno) + ": " + error;
            return false;
        }
    }
    return true;
}

bool ConfigLoader::loadCollecting(std::vector<std::string>& failed)
{
    const std::string& path = engine.global.getStartupFiles().startupFile;
    if (path.empty()) return true;

    std::string content;
    if (!engine.global.getFileSystem().readFile(path, content))
        return true; // no startup config yet -- boot with defaults

    return loadTextCollecting(content, failed);
}

bool ConfigLoader::loadTextCollecting(const std::string& text, std::vector<std::string>& failed)
{
    error.clear();
    failed.clear();

    // A leftover `{}`/`[]`/`null` JSON placeholder means "no config".
    {
        const std::string bare = trim(text);
        if (bare.empty() || bare == "{}" || bare == "[]" || bare == "null")
            return true;
    }

    LoadingGuard loadingGuard(engine.global);

    if (!enterConfigMode(*session))
    {
        failed.push_back("enable / configure terminal");
        return false;
    }

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line))
    {
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '!') continue; // '!' marks a comment line in this config syntax
        if (isModeEntry(trimmed)) continue;

        if (!executeLine(line))
            failed.push_back(trimmed);
    }
    return failed.empty();
}

bool ConfigLoader::executeLine(std::string& line)
{
    if (!session->executeCommand(line, /*quiet=*/false)) // TEMP: false -> diagnostic print
    {
        error = "failed to apply: \"" + trim(line) + "\"";
        return false;
    }
    return true;
}
} // namespace cli
