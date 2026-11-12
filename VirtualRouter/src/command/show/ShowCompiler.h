/**
 * @file ShowCompiler.h
 * @brief Compiles the show formats' XML into the show sections.
 * @ingroup COMMAND_SHOW
 */

#ifndef SHOW_COMPILER_HPP
#define SHOW_COMPILER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "command/Compiler.h"
#include "nodes/Element.hpp"

/**
 * @namespace show::compiler
 * @brief Turns show format XML files into the records of the command binary's show sections.
 */
namespace show::compiler
{
/**
 * @brief Every `cmd` path used in one show format.
 * @ingroup COMMAND_SHOW
 *
 * A `cmd` attribute selects the part of a format that applies to a typed command, such as `neighbors`. A `cmd` nested
 * inside another continues the outer one, so the path of an inner element is its ancestors' words first, with a '/'
 * between one element's words and the next: `neighbors/detail`. The paths are not written to the binary. The top-level
 * compile() checks them against the grammar, because a path the user cannot type would make part of the format
 * unreachable.
 */
struct CmdPaths
{
    std::string format;             ///< Name of the format the paths belong to, as declared by its <show name="..."> root.
    std::vector<std::string> paths; ///< One path for every element in the format that has a `cmd`, in document order.
};

/**
 * @brief What the show compiler produces for one directory of formats.
 * @ingroup COMMAND_SHOW
 *
 * @c formats, @c elements and @c attributes become the show sections of the binary as they are; @c cmdPaths and
 * @c sourceHash are used while linking. Identical runs of elements, and of attributes, are stored once and shared,
 * even between different formats, and an element's children are placed before the element itself.
 */
struct Output
{
    std::vector<Format> formats;      ///< One per format, sorted by the hash of its name. Each names its root element by index into @c elements.
    std::vector<Element> elements;    ///< The elements of every format. An element's children are consecutive entries.
    std::vector<Attribute> attributes; ///< The attributes of every element, each element's run sorted by key. An attribute left at its default value is not stored.
    std::vector<CmdPaths> cmdPaths;   ///< One entry per format, in the order the files were read (sorted by path), for checking against the grammar.
    uint32_t sourceHash = 0;          ///< command::hashDir() of the directory when compiled; 0 when it could not be read or does not exist.
};

/**
 * @brief Compiles every show format file in a directory.
 *
 * Reads each `.xml` file under @p dir in path order. A file that is empty or only whitespace is skipped as a placeholder.
 * Every other file becomes one format, named by its own `<show name="...">` root attribute rather than by the file's
 * name, so a file's name is purely organizational and may differ freely from its format's name. A file may
 * declare `<define>` blocks that `<use>` elements expand; a use resolves to a define in its own file first, otherwise to
 * the single one declared in another file. Every element and attribute is checked against the show schema, attribute
 * values are encoded into their binary form, and strings are interned into @p ctx.
 *
 * @param ctx The compile state; the strings of all formats are interned into its pool, which the grammar compiler also uses.
 * @param dir The directory of format files. An empty name, or a directory that does not exist, compiles no formats.
 * @return The three show sections, the `cmd` paths to check, and the hash of the sources.
 *
 * @throws std::runtime_error When a file is not valid XML or its root is not `<show>`; the root's `name` attribute is
 *         missing or not a valid name; an element, attribute or attribute value does not match the schema; a required
 *         attribute is missing; a `<use>` names no define or a name that several other files declare, or a define that
 *         uses itself directly or through others; two files declare the same format name; two names hash to the same
 *         value; or a section would exceed a 32-bit count. The message starts "show::compiler:" and names the file.
 */
Output compile(command::CompileContext& ctx, const std::string& dir);
}

#endif // SHOW_COMPILER_HPP
