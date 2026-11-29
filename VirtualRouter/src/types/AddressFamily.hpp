/**
 * @file AddressFamily.hpp
 * @brief Address family (IPv4, IPv6) enumeration and utilities.
 * @ingroup TYPES
 */

#ifndef ADDRESS_FAMILY_HPP
#define ADDRESS_FAMILY_HPP

#include <cstdint>

#include "registry/show/Annotations.hpp"

namespace types
{

/**
 * @enum AddressFamily
 * @brief Enumerates the supported address families for routing.
 */
enum class AddressFamily : uint8_t
{
    NONE [[= show::Label{"none"}]] = 0,   ///< No specific family; used as a wildcard/unset sentinel, e.g. "match any address family".
    IPv4 [[= show::Label{"IPv4"}]] = 4,   ///< IPv4 address family.
    IPv6 [[= show::Label{"IPv6"}]] = 16    ///< IPv6 address family.
};

} // namespace types

#endif // ADDRESS_FAMILY_HPP

