/**
 * @file Ethernet.h
 * @brief Raw Ethernet frame construction helpers for the infrastructure layer.
 */

/**
 * @defgroup INFRASTRUCTURE Network Infrastructure
 * @brief ARP/NDP cache, Ethernet framing, IP packet processing.
 */

#ifndef ETHERNET_H
#define ETHERNET_H

#include <cstdint>

namespace interface { class Interface; }
namespace processing { class PacketBuilder; }

/**
 * @namespace infrastructure::ethernet
 * @brief Helpers for constructing and sending raw Ethernet frames.
 * @ingroup INFRASTRUCTURE
 */
namespace infrastructure::ethernet
{
    /**
     * @brief Fill the previously reserved Ethernet header and enqueue the frame for TX.
     *
     * Writes the source MAC (read from @p iface), destination MAC, and
     * EtherType into the header slot most recently reserved on @p packetInfo
     * (by @ref reserve() or an earlier nextBuildHeader() consumer), then hands
     * the finished frame to @p iface->enqueuePacket() -- this call both
     * builds the header and sends the frame.
     *
     * @param iface     Interface supplying the source MAC address and the send path.
     * @param packetInfo PacketBuilder holding the frame buffer, with an Ethernet header already reserved.
     * @param destMac   Destination MAC address (48-bit packed into 64 bits, network order).
     * @param type      EtherType value (e.g. 0x0800 for IPv4, 0x86DD for IPv6).
     * @return True on success; false if @p packetInfo has no unconsumed reserved header to write into (e.g. reserve() was never called or was already consumed).
     */
    bool build(interface::Interface* iface, processing::PacketBuilder& packetInfo, uint64_t destMac, uint16_t type);

    /**
     * @brief Reserve space in @p packetInfo for an Ethernet header without filling it.
     *
     * Used when the destination MAC is not yet known (e.g. pending ARP resolution).
     * The caller must fill the reserved region before calling send().
     *
     * @param packetInfo PacketBuilder to reserve space in.
     * @return True if reservation succeeded; false if the buffer is full.
     */
    bool reserve(processing::PacketBuilder& packetInfo);
} // namespace infrastructure::ethernet

#endif // ETHERNET_H

