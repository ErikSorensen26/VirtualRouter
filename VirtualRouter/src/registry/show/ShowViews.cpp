// ShowViews.cpp

#include "ShowViews.h"

#include "core/Global.h"
#include "registry/show/global/EigrpShow.h"
#include "registry/show/global/VersionShow.h"

namespace show
{
namespace
{
// A tree rooted at the Global reads it directly; any other root is built per show from the Global and the typed words.
template <typename TREE>
ShowContext makeContext(core::Global& global, const action::ShowHashes& words)
{
    if constexpr (std::is_same_v<typename TREE::Root, core::Global>)
        return ShowContext::of<TREE>(global);
    else
        return ShowContext::owning<TREE>(TREE::Root::make(global, words));
}
}

std::optional<ShowContext> viewOf(std::string_view format, core::Global& global, const action::ShowHashes& words)
{
#define SHOW_VIEW_CASE(NAME, TREE) \
    if (format == NAME) return makeContext<TREE>(global, words);
    SHOW_VIEW_LIST(SHOW_VIEW_CASE)
#undef SHOW_VIEW_CASE
    return std::nullopt;
}

bool hasView(std::string_view format)
{
#define SHOW_VIEW_HAS(NAME, TREE) if (format == NAME) return true;
    SHOW_VIEW_LIST(SHOW_VIEW_HAS)
#undef SHOW_VIEW_HAS
    return false;
}
}
