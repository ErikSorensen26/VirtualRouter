/**
 * @file GlobalTypes.hpp
 * @brief Value types held by fields of the global registry.
 * @ingroup CONFIG_GLOBAL
 */

#ifndef CONFIG_GLOBAL_TYPES_HPP
#define CONFIG_GLOBAL_TYPES_HPP

#include <cstdint>

#include "types/IPAddress.h"
#include "types/Mac.h"

#include "registry/schema/TupleSchema.hpp"
#include "interface/configs/InterfaceType.hpp"

namespace config
{
/// @brief A static IPv6 neighbor entry: address, interface and MAC.
struct [[= schema::TupleSchema{}]] GlobalIPv6Neighbor
{
    types::IPv6Address address{};
    ::interface::InterfaceKey iface{};
    types::Mac mac{};
    bool operator==(const GlobalIPv6Neighbor&) const = default;
};

/// @brief An inclusive range of line numbers.
struct [[= schema::TupleSchema{}]] GlobalLineRange
{
    uint16_t start{};
    uint16_t end{};
    bool operator==(const GlobalLineRange&) const = default;
};
}

#endif // CONFIG_GLOBAL_TYPES_HPP
