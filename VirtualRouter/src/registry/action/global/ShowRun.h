/**
 * @file ShowRun.h
 * @brief The one handler every SHOW_ACTION entry runs.
 * @ingroup ACTION
 */

#ifndef ACTION_SHOW_RUN_H
#define ACTION_SHOW_RUN_H

#include <string_view>

#include "registry/action/ActionTypes.hpp"
#include "cli/modes/Context.hpp"

namespace action
{
/// @brief Renders the show format @p format against its view and prints it; the typed @p words pick its cmd elements.
void runShow(cli::Context& ctx, std::string_view format, const ShowHashes& words);
}

#endif // ACTION_SHOW_RUN_H
