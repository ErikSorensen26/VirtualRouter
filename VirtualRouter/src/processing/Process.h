/**
 * @file Process.h
 * @brief Packet processing pipeline entry point.
 * @ingroup PROCESSING
 */

/**
 * @defgroup PROCESSING Processing
 * @brief Packet processing pipeline: encapsulation, decapsulation, and packet builder.
 */

// Process.h

#ifndef PROCESS_H
#define PROCESS_H

#include <cstdint>
#include <cstddef>

#include "packet/PacketStructure.h"

namespace core { class VirtualRouter; }
namespace interface { class Interface; }

namespace processing
{

using PacketInfo = packet::PacketInfo;

/**
 * @brief Dispatch an already-parsed packet across its protocol layers.
 *
 * Walks @p packet's header entries (as filled in by processing::inspect()/
 * decapsulate()) and handles each recognized protocol in turn: replies to
 * ARP requests and feeds ARP/NDP replies to @p interface, hands EIGRP/OSPF
 * payloads to the matching routing process on @p vrf, and routes DHCP
 * packets to the client/server path based on port direction. Protocols with
 * no handling yet (TCP, ICMP, DHCPv6, ESP/AH, ...) are skipped.
 *
 * @param data Raw frame bytes that @p packet's header offsets index into.
 * @param len  Length of @p data in bytes.
 *
 * @note @p interface must be valid and properly initialized; several
 *       branches dereference it unconditionally.
 */
void processPacket(const uint8_t* data, size_t len, PacketInfo& packet, core::VirtualRouter* vrf, interface::Interface* interface);

} // namespace processing

#endif

