// TreeCompiler.hpp: compiles the grammar's JSON into the command tree's sections.

#ifndef TREE_COMPILER_HPP
#define TREE_COMPILER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "command/Compiler.hpp"
#include "nodes/Command.h"
#include "nodes/ModeEntry.h"

namespace cli::tree::compiler
{
/// @brief What the tree compiler emits: its two sections and the hash of the sources they came from.
struct Output
{
    std::vector<ModeEntryNode> modes;
    std::vector<CommandNode> nodes;
    uint32_t sourceHash = 0;
};

/// @brief Compiles every grammar file under @p dir; must run before anything else interns into @p ctx.
Output compile(command::CompileContext& ctx, const std::string& dir);

/// @brief Compiles a grammar directory alone, with no show formats, into a complete binary.
std::vector<std::byte> flattenDir(const std::string& dir);
}

#endif // TREE_COMPILER_HPP
