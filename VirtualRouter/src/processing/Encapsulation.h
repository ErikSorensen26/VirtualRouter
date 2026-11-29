/**
 * @file Encapsulation.h
 * @brief Finalizes a builder's already-written headers: lengths and checksums, outermost first.
 * @ingroup PROCESSING
 */

// Encapsulation.h

#ifndef ENCAPSULATION_H
#define ENCAPSULATION_H

#include "packet/PacketStructure.h"

namespace processing
{

class PacketBuilder;
using HeaderType = packet::HeaderType;

/**
 * @brief Walks a builder's already-written headers and fills in their length/checksum fields.
 *
 * The headers themselves were written earlier by whatever built the packet; this pass
 * fills in the fields that can only be computed once every header after them exists --
 * total length, and a checksum covering the rest of the frame.
 *
 * IPV4 and IPV6 get their length field set; IPV4, ICMP, TCP, UDP, EIGRP, and OSPFV3 get a
 * checksum computed via @ref security::checksum::calculateChecksum (TCP/UDP/OSPFV3 build an
 * IPv4 or IPv6 pseudo-header first, found by scanning back to the nearest enclosing
 * IPV4/IPV6 header). ETHERNET, ARP, MPLS, AH, ESP, OSPFV2, DHCP, DHCPV6, DHCPV6_RELAY, and
 * ENCAPSULATE are recognized but need no finishing step here and are skipped. Any other
 * header type fails the call.
 *
 * @param packet Builder holding the already-written headers; finished in place.
 * @return True once every header has been finished; false if a TCP/UDP/OSPFV3 header has
 *         no enclosing IP header, a TCP header's length is not a multiple of 4, or an
 *         unrecognized header type is encountered.
 */
bool encapsulate(PacketBuilder& packet);

} // namespace processing

#endif // ENCAPSULATION_H

