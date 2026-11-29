/**
 * @file ShowDefines.h
 * @brief Expands <define> and <use> in a show format before it is compiled.
 * @ingroup COMMAND_SHOW
 */

#ifndef SHOW_DEFINES_HPP
#define SHOW_DEFINES_HPP

#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "utils/text/Xml.hpp"

namespace show::compiler
{
using Source = ::utils::xml::Element;

/// @brief The <define>s of one file by name.
using Defines = std::unordered_map<std::string, Source>;

/// @brief Whether @p v is a valid XML name.
bool isNcName(std::string_view v);

/// @brief Whether @p s holds nothing but whitespace.
bool onlyWhitespace(std::string_view s);

/// @brief Finds the define a <use> names: one in the same file wins, otherwise the only one any other file declares.
struct DefineLookup
{
    const Defines& local;
    const std::unordered_map<std::string, std::vector<std::pair<std::string, const Source*>>>& global;
    const std::string& file;

    /// @return the define, or null when none is declared; throws when several other files declare it.
    const Source* find(const Source& use, const std::string& name) const;
};

/// @brief Takes the <define>s off the root of a file; they are expanded into the uses of every file once all are read.
Defines takeDefines(Source& root, const std::string& file);

/**
 * @brief Replaces every <use name="x"/> under @p e by the blocks of <define name="x">.
 *
 * A use that carries a condition keeps it on a neutral <section indent="0"> around the blocks.
 * @param stack the names being expanded, to catch a define that uses itself.
 * @param e Element whose subtree is expanded in place.
 * @param defs Looks a definition up by name.
 * @param file Source file name, for errors.
 */
void expandUses(Source& e, const DefineLookup& defs, std::vector<std::string>& stack, const std::string& file);
}

#endif // SHOW_DEFINES_HPP
