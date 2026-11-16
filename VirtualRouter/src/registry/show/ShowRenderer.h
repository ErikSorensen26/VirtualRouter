/**
 * @file ShowRenderer.h
 * @brief The one handler every SHOW_ACTION entry runs.
 * @ingroup SHOW
 */

#ifndef SHOW_RENDERER_H
#define SHOW_RENDERER_H

#include <span>
#include <string>
#include <string_view>

#include "registry/show/ShowContext.hpp"
#include "cli/modes/Context.hpp"

namespace action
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
 * For a format whose scope was already resolved by the action hierarchy that reached it (a protocol show narrowed
 * by vrf/AS/family) rather than built generically from the typed words.
 *
 * @param ctx      Execution context the output goes to.
 * @param format   Name of the format to render.
 * @param values   The already-resolved values the format's `${...}` names read.
 * @param cmdWords Hashes of the typed words; they pick among the format's `cmd`/`if-cmd` sections.
 */
void runShow(cli::Context& ctx, std::string_view format, show::ShowContext& values, std::span<const uint32_t> cmdWords);

/**
 * @brief Like the @p format overload above, but looks the format up by its name's hash.
 *
 * For a caller that only has the hash, such as a hasShow() node's showFormatHash() (see cli::execution::handleShow),
 * so the name is not recovered just to be hashed again.
 *
 * @param ctx        Execution context the output goes to.
 * @param formatHash Token hash of the format name.
 * @param values     The already-resolved values the format's `${...}` names read.
 * @param cmdWords   Hashes of the typed words; they pick among the format's `cmd`/`if-cmd` sections.
 */
void runShow(cli::Context& ctx, uint32_t formatHash, show::ShowContext& values, std::span<const uint32_t> cmdWords);
}

#endif // SHOW_RENDERER_H
