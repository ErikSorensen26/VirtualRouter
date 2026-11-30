/**
 * @file ShowViews.h
 * @brief Which prop tree backs which show format.
 * @ingroup SHOW
 */

#ifndef SHOW_VIEWS_H
#define SHOW_VIEWS_H
#if 0 // no longer needed: cli::execution::withShowStat/tryShowOn (ShowExecutor.hpp) resolves
      // every show generically off the live registry scope -- including show version, which
      // does not get a special Global-rooted exception either (Erik, 2026-11-02). Left
      // disabled rather than deleted/edited.

#include <optional>
#include <string_view>

#include "ShowContext.hpp"
#include "registry/action/ActionTypes.hpp"

namespace core { class Global; }

/**
 * @brief One line per show format whose data is built generically from the typed words.
 *
 * A format whose scope the action hierarchy already resolved before reaching here -- a protocol show
 * narrowed by vrf/AS/family, like `show eigrp` (see EigrpShowActions.h) -- is not listed: its render calls
 * action::runShow's ShowContext overload directly instead of going through viewOf().
 */
#define SHOW_VIEW_LIST(X) \
    X("version", show::version::Tree)

namespace show
{
/**
 * @brief The values the format named @p format renders against; nullopt when no prop tree backs it.
 * @param words The keywords and values typed after the show action's own, for a view that narrows what it lists.
 */
std::optional<ShowContext> viewOf(std::string_view format, core::Global& global, std::span<const uint32_t> words);

/// @brief Whether a prop tree backs the format named @p format.
bool hasView(std::string_view format);
}

#endif // 0
#endif // SHOW_VIEWS_H
