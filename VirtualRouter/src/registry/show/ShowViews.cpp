// ShowViews.cpp
#if 0 // no longer needed: see ShowViews.h

#include "ShowViews.h"

#include "core/Global.h"
#include "registry/show/global/VersionShow.h"

namespace show
{
namespace
{
// Every SHOW_VIEW_LIST entry is rooted at core::Global; a protocol-scoped show goes through withShowStat instead.
template <typename TREE>
ShowContext makeContext(core::Global& global)
{
    static_assert(std::is_same_v<typename TREE::Root, core::Global>,
        "SHOW_VIEW_LIST is for Global-rooted views only; a protocol-scoped show belongs in withShowStat instead.");
    return ShowContext::of<TREE>(global);
}
}

std::optional<ShowContext> viewOf(std::string_view format, core::Global& global, std::span<const uint32_t> words)
{
    (void)words; // Unused: every view here is Global-rooted; kept so callers matching action::runShow's words-based overload need no change.
#define SHOW_VIEW_CASE(NAME, TREE) \
    if (format == NAME) return makeContext<TREE>(global);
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

#endif // 0
