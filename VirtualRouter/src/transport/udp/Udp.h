/**
 * @file Udp.h
 * @brief Stateless helpers for reserving and building UDP headers in a PacketBuilder pipeline.
 */

/**
 * @defgroup UDP UDP
 * @ingroup TRANSPORT
 * @brief UDP header building helpers.
 */

#ifndef UDP_H
#define UDP_H

#include <cstdint>
#include <AddressFamily.hpp>

namespace processing { class PacketBuilder; }
namespace infrastructure { namespace ippacket { struct BuildIP; } }

/**
 * @namespace transport::udp
 * @brief Stateless UDP header construction utilities.
 *
 * These free functions operate on the shared @ref processing::PacketBuilder and
 * @ref infrastructure::ippacket::BuildIP abstractions, inserting UDP layer
 * metadata without owning any state themselves. The caller is responsible for
 * sequencing `reserveUDP` before `buildUdp`.
 */
namespace transport::udp
{

/**
 * @brief Reserves space for the enclosing IP header and a UDP header in the given packet builder.
 *
 * Reserves an IPv4 or IPv6 header (via infrastructure::ippacket::reserveIpv4
 * /reserveIpv6) followed by a UDP header, so the two are adjacent for
 * @ref buildUdp to fill in later.
 *
 * @param packetInfo The packet builder whose buffer will be advanced.
 * @param af         Address family selecting IPv4 or IPv6 reservation.
 */
void reserveUDP(processing::PacketBuilder& packetInfo, types::AddressFamily af);

/**
 * @brief Fills in the UDP source/destination port and builds the enclosing IP header.
 *
 * @param af              Address family of the enclosing IP packet.
 * @param ipBuild         In-progress IP packet build context that holds the
 *                        pseudo-header and buffer.
 * @param sourcePort      UDP source port in host byte order.
 * @param destinationPort UDP destination port in host byte order.
 * @param fragmentOffset  Unused by the current implementation.
 *
 * @note The length and checksum fields are left as placeholders here;
 * processing::encapsulate() fills both in on the send path, where the enclosing
 * IP header's source address is available for the pseudo-header.
 */
void buildUdp(
    types::AddressFamily af,
    infrastructure::ippacket::BuildIP& ipBuild,
    uint16_t sourcePort,
    uint16_t destinationPort,
    uint16_t fragmentOffset = 0
);

} // namespace transport::udp

#endif // UDP_H
