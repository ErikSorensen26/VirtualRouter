/**
 * @file TreeCompiler.h
 * @brief Compiles the grammar's JSON into the command tree's sections.
 * @ingroup COMMAND_TREE
 */

#ifndef TREE_COMPILER_HPP
#define TREE_COMPILER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "command/Compiler.h"
#include "nodes/Command.h"
#include "nodes/ModeEntry.h"

/**
 * @namespace cli::tree::compiler
 * @brief Turns grammar JSON files into the records of the command binary's tree sections.
 */
namespace cli::tree::compiler
{
/**
 * @brief What the grammar compiler produces for one directory of grammar files.
 * @ingroup COMMAND_TREE
 *
 * @c modes and @c nodes become the tree sections of the binary as they are; @c sourceHash is used while linking.
 * Identical subtrees are stored once and shared, which is why @c nodes can be much smaller than one record per
 * command line, and a node's children are placed depth-first from each mode's root.
 */
struct Output
{
    std::vector<ModeEntryNode> modes; ///< One entry per (prompt, variant) mode file, naming the registry it writes to and the root of its command tree.
    std::vector<CommandNode> nodes;   ///< Every command-tree node, shared subtrees stored once; a node's children are a contiguous run named by offset and count.
    uint32_t sourceHash = 0;          ///< command::hashDir() of the directory when compiled; 0 when it could not be read or does not exist.
};

/**
 * @brief Compiles every grammar file in a directory into the tree sections.
 *
 * Each `.json` file under @p dir is either a variables file (stemmed `variables`, or sitting inside a directory
 * named `variables`) or a mode file naming a `prompt` and its `commands`. A mode file may instead wrap several variants of
 * one prompt in a dictionary keyed by variant name. Every command object is checked against the known grammar keys,
 * config and action references are resolved against the registries compiled into this program, and identical
 * subtrees are merged. Interned strings get 16-bit ids in the tree's records, so this must be the first thing to
 * intern into @p ctx's pool; the show compiler runs after it for that reason.
 *
 * @param ctx The compile state; @p ctx.strings must be empty when this is called, and is where the tree's strings are interned.
 * @param dir The directory of grammar files.
 * @return The mode and command-node sections, and the hash of the sources.
 *
 * @throws std::runtime_error When @p ctx already holds interned strings; @p dir is not a directory or holds no mode
 *         files; a file is malformed JSON, has an unknown key, a wrong value type, or names a mode, registry,
 *         config field or action that does not exist; two mode files share a prompt and variant; or a section would
 *         exceed a 32-bit count. The message starts "cli::grammar:" and names the file.
 */
Output compile(command::CompileContext& ctx, const std::string& dir);

/**
 * @brief Compiles a grammar directory alone, with no show formats, into a complete command binary.
 *
 * A convenience for tools and tests that want a tree without a show directory; equivalent to calling
 * command::compile() with an empty show directory.
 *
 * @param dir The directory of grammar files.
 * @return The complete binary, ready to write to a file or open as an Image.
 *
 * @throws std::runtime_error Under the same conditions as compile(), plus command::compile()'s own.
 */
std::vector<std::byte> flattenDir(const std::string& dir);
}

#endif // TREE_COMPILER_HPP
