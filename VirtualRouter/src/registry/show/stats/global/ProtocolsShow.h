/**
 * @file ProtocolsShow.h
 * @brief The row each routing protocol's stat gives `show ip protocols`.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_PROTOCOLS_SHOW_H
#define SHOW_PROTOCOLS_SHOW_H

#include <string>
#include <utility>

#include "types/IPAddress.h"
#include "registry/show/data/Stat.hpp"

namespace show
{
/// @brief One routing protocol process as `show ip protocols` lists it; each protocol's stat builds its own row per fetch.
struct ProtocolStat : StatBase<ProtocolStat>
{
    /**
     * @brief Builds the row of one routing protocol process.
     *
     * @param protocol    The process as a show names it, e.g. "ospf 1".
     * @param router_id   The process's router id; unspecified while it has none.
     * @param router_type The process's border roles; empty for a protocol that has none.
     */
    ProtocolStat(std::string protocol, types::IPv4Address router_id, std::string router_type)
        : protocol(std::move(protocol)), router_id(router_id), router_type(std::move(router_type)) {}

    const std::string protocol;          ///< "ospf 1", "eigrp 100", "bgp 65001".
    const types::IPv4Address router_id;  ///< Unspecified while the process has none.
    const std::string router_type;       ///< Empty for a protocol that has none.
};
}

#endif // SHOW_PROTOCOLS_SHOW_H
