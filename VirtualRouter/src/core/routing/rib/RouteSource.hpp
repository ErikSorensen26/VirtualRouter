/**
 * @file RouteSource.hpp
 * @brief Enumeration of routing protocol sources that can install routes.
 * @ingroup CORE_ROUTING_RIB
 */

#ifndef RIB_SOURCE_HPP
#define RIB_SOURCE_HPP

#include <cstdint>

namespace core
{

/**
 * @brief Identifies the protocol or mechanism that originated a route.
 *
 * Each `RibEntry` carries a `RouteSource` tag so `RouteWatcher` protocol-level
 * subscriptions can filter by source. The tag itself carries no ordering or
 * administrative distance -- `RibEntry::adminDistance` is set independently
 * by whatever code constructs the entry (often read from a per-protocol
 * config value), and that is what the RIB's best-path selection actually
 * compares.
 */
enum class RouteSource : uint8_t
{
    DYNAMIC,         ///< Routes learned from a mechanism with no dedicated enumerator; currently IPv6 default routes from NDP router discovery (see Ndp.cpp).
    CONNECTED,       ///< Directly connected interface prefix.
    STATIC,          ///< Administratively configured static route.
    EIGRP_INTERNAL,  ///< EIGRP internal (intra-AS) route.
    EIGRP_EXTERNAL,  ///< EIGRP external (redistributed) route.
    OSPF_INTRA,      ///< OSPF intra-area route (LSA type 1/2).
    OSPF_INTER,      ///< OSPF inter-area route (LSA type 3).
    OSPF_EXTERNAL,   ///< OSPF external route (LSA type 5).
    OSPF_NSSA,       ///< OSPF NSSA external route (LSA type 7).
    BGP,             ///< Border Gateway Protocol route.
    RIP,             ///< Routing Information Protocol route.
    UNKNOWN          ///< Source not identified.
};

} // namespace core

#endif // RIB_SOURCE_HPP
