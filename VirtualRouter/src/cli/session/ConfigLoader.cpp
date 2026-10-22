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

    std::istringstream iss(text);
    std::string line;
    size_t lineno = 0;
    while (std::getline(iss, line))
    {
        ++lineno;
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '!') continue; // '!' marks a comment line in this config syntax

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

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line))
    {
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '!') continue; // '!' marks a comment line in this config syntax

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
