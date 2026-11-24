/**
 * @file Renderer.h
 * @brief Renders a show format against a resolved stat and prints it: the last step of the show executor.
 * @ingroup SHOW
 */

#ifndef SHOW_RENDERER_H
#define SHOW_RENDERER_H

#include <span>
#include <string>
#include <string_view>

#include "registry/show/data/Context.hpp"
#include "cli/modes/Context.hpp"

namespace show
{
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
 * @param typedValues The values typed on the line, as typed; a format's `@N` names them by position.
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
 * @param typedValues The values typed on the line, as typed; a format's `@N` names them by position.
 * @return False when the format was not rendered, because it was not found or its stat does not serve it.
 */
bool runShow(cli::Context& ctx, uint32_t formatHash, show::ShowContext& values, std::span<const uint32_t> cmdWords,
             std::span<const std::string> typedValues = {});
}

#endif // SHOW_RENDERER_H
