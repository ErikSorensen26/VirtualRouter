// ShowCompiler.hpp: compiles the show formats' XML into the show sections.

#ifndef SHOW_COMPILER_HPP
#define SHOW_COMPILER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "command/Compiler.hpp"
#include "nodes/Element.hpp"

namespace show::compiler
{
/// @brief One format's cmd paths, its ancestors' cmds in front and a / between elements; not linked, only checked against the grammar.
struct CmdPaths
{
    std::string format;
    std::vector<std::string> paths;
};

/// @brief What the show compiler emits: its three sections and the hash of the sources they came from.
struct Output
{
    std::vector<Format> formats;
    std::vector<Element> elements;
    std::vector<Attribute> attributes;
    std::vector<CmdPaths> cmdPaths;
    uint32_t sourceHash = 0;
};

/// @brief Compiles every format file under @p dir, one format per file named by its stem; none when @p dir is missing.
Output compile(command::CompileContext& ctx, const std::string& dir);
}

#endif // SHOW_COMPILER_HPP
