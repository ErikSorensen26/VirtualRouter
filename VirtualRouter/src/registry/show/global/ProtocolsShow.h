/**
 * @file ProtocolsShow.h
 * @brief The row each routing protocol's stat gives `show ip protocols`.
 */

#ifndef SHOW_PROTOCOLS_SHOW_H
#define SHOW_PROTOCOLS_SHOW_H

#include <string>

#include "registry/show/ShowBuilder.hpp"

namespace show
{
/// @brief One routing protocol process as `show ip protocols` lists it; each protocol's stat describes itself.
struct ProtocolStat : StatBase<ProtocolStat>
{
    ProtocolStat() = default;

    std::string protocol;     ///< "ospf 1", "eigrp 100", "bgp 65001".
    std::string router_id;
    std::string router_type;  ///< Empty for a protocol that has none.
};
}

#endif // SHOW_PROTOCOLS_SHOW_H
