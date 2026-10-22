/**
 * @file ShowViews.h
 * @brief Which prop tree backs which show format.
 * @ingroup SHOW
 */

#ifndef SHOW_VIEWS_H
#define SHOW_VIEWS_H

#include <optional>
#include <string_view>

#include "ShowContext.hpp"
#include "registry/action/ActionTypes.hpp"

namespace core { class Global; }

// One line per show format that has data: its format name and the prop tree it reads.
#define SHOW_VIEW_LIST(X) \
    X("version", show::version::Tree) \
    X("eigrp", show::eigrp::Tree)

namespace show
{
/**
 * @brief The values the format named @p format renders against; nullopt when no prop tree backs it.
 * @param words The keywords and values typed after the show action's own, for a view that narrows what it lists.
 */
std::optional<ShowContext> viewOf(std::string_view format, core::Global& global, const action::ShowHashes& words);

/// @brief Whether a prop tree backs the format named @p format.
bool hasView(std::string_view format);
}

#endif // SHOW_VIEWS_H
