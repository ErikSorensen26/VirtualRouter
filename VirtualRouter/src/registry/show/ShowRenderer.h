/**
 * @file ShowRenderer.h
 * @brief Renders a show format against a resolved stat and prints it: the last step of the show executor.
 * @ingroup SHOW
 */

#ifndef SHOW_RENDERER_H
#define SHOW_RENDERER_H

#include <span>
#include <string>
#include <string_view>

#include "registry/show/ShowContext.hpp"
#include "cli/modes/Context.hpp"

namespace show
{
/**
 * @brief Keeps the lines of @p text that the running line's `| include|exclude|begin <regex>` lets through.
 *
 * @param ctx  Context whose session carries the filter.
 * @param text Output with `\n` or `\r\n` line ends.
 * @return @p text unchanged when the line has no filter.
 */
std::string filterOutput(cli::Context& ctx, const std::string& text);

/// @brief Renders the show format @p format against the Global stat (see core::Global::stat); the typed @p words pick its cmd elements.
void runShow(cli::Context& ctx, std::string_view format, std::span<const uint32_t> words);

/**
 * @brief Renders the show format @p format against an already-resolved @p values and prints it.
 *
 * When @p values requires known names (ShowContext::requireKnownNames()), nothing is printed and false is returned if
 * the sections @p cmdWords select read a name its stat does not declare: the stat does not serve the format.
 *
 * The stat behind @p values is the one the show executor found in the scope the line resolved to.
 *
 * @param ctx      Execution context the output goes to.
 * @param format   Name of the format to render.
 * @param values   The already-resolved values the format's `${...}` names read.
 * @param cmdWords Hashes of the typed keywords; they pick among the format's `cmd`/`if-cmd` sections.
 * @param typedValues The values typed on the line, as typed; a format reads them as `${arg}` (see show::typed::Stat).
 * @return False when the format was not rendered, because it was not found or its stat does not serve it.
 */
bool runShow(cli::Context& ctx, std::string_view format, show::ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues = {});

/**
 * @brief Like the @p format overload above, but looks the format up by its name's hash.
 *
 * For a caller that only has the hash, such as a hasShow() node's showFormatHash() (see cli::execution::handleShow),
 * so the name is not recovered just to be hashed again.
 *
 * @param ctx        Execution context the output goes to.
 * @param formatHash Token hash of the format name.
 * @param values     The already-resolved values the format's `${...}` names read.
 * @param cmdWords   Hashes of the typed keywords; they pick among the format's `cmd`/`if-cmd` sections.
 * @param typedValues The values typed on the line, as typed; a format reads them as `${arg}` (see show::typed::Stat).
 * @return False when the format was not rendered, because it was not found or its stat does not serve it.
 */
bool runShow(cli::Context& ctx, uint32_t formatHash, show::ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues = {});
}

#endif // SHOW_RENDERER_H
