// VersionShow.h: the props `show version` hands its format (show/formats/version.xml).

#ifndef SHOW_VERSION_SHOW_H
#define SHOW_VERSION_SHOW_H

#include <utility>
#include <vector>

#include "registry/show/ShowBuilder.hpp"
#include "hardware/HardwareManager.h"

namespace core { class Global; }

namespace show::version
{
// One kernel interface type and the ifindices the hardware manager found for it.
using PortGroup = const std::pair<const interface::InterfaceType, std::vector<uint32_t>>;
}

// hostname:  PROP, a scalar of the root
// hardware:  PROP with a parent, a scalar whose children read the hardware manager
// port_type: PROP_LIST with a parent, one item per interface type, its children read per item
// ifindex:   PROP_LIST, a list per port_type item
#define VERSION_PROPS(X) \
    PROP(X, hostname), \
    PROP(X, hardware, ::hardware::HardwareManager, \
        PROP(X, port_total), \
        PROP_LIST(X, port_type, show::version::PortGroup, \
            PROP(X, port_count), \
            PROP_LIST(X, ifindex)))

namespace show
{
DEFINE_PROP_TREE(version, VERSION_PROPS, core::Global)
}

#undef VERSION_PROPS

#endif // SHOW_VERSION_SHOW_H
