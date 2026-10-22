/**
 * @file Decapsulation.h
 * @brief Free functions that parse a raw frame's headers into a PacketInfo, layer by layer.
 * @ingroup PROCESSING
 */

// Decapsulation.h

#ifndef DECAPSULATION_H
#define DECAPSULATION_H

#include <cstdint>
#include <cstddef>

#include "packet/PacketStructure.h"

namespace processing
{

using PacketInfo = packet::PacketInfo;

/**
 * @brief Parses the Layer 2 through Layer 3 headers of a frame into @p packet.
 *
 * Parses Ethernet, then (if present) one VLAN/MPLS/ARP header, then IPv4 or IPv6.
 * An ARP frame is fully handled here and returns immediately; an IPv4/IPv6 frame
 * leaves `packet.offset` positioned at the start of its payload for @ref decapsulate
 * to continue. Each parsed header is appended to `packet.headers`.
 *
 * @param packet[out] Receives the parsed header list; `offset`/`count` must start at 0.
 * @param data        Raw frame bytes, starting at the Ethernet header.
 * @param len         Total length of @p data in bytes.
 * @return True if a recognized header chain was parsed; false on a malformed or
 *         unsupported header.
 */
bool inspect(PacketInfo& packet, uint8_t* data, size_t len);

/**
 * @brief Continues parsing from where @ref inspect left off, through IP-in-IP
 * encapsulation and the Layer 4-7 payload.
 *
 * Reads the protocol number out of the most recently parsed IPv4/IPv6 header and
 * dispatches on it: ICMP, ICMPv6, TCP, UDP, EIGRP, and OSPF are parsed directly;
 * IP-in-IP (IPv4 or IPv6) is parsed and the loop continues one more layer down.
 * A UDP payload matching the DHCP or DHCPv6 client/server port pair is parsed as
 * such; any other UDP payload is left unparsed past the UDP header.
 *
 * @param packet[out] The in-progress header list from @ref inspect; continued in place.
 * @param data        Raw frame bytes, same buffer passed to @ref inspect.
 * @param len         Total length of @p data in bytes.
 * @return True if the payload was fully parsed (or intentionally left as opaque
 *         UDP payload); false on a malformed or unrecognized protocol.
 */
bool decapsulate(PacketInfo& packet, uint8_t* data, size_t len);

} // namespace processing

#endif // DECAPSULATION_H

