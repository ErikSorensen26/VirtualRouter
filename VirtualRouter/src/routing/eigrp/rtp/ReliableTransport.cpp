// ReliableTransport.cpp

/*
 * implicit acks are always allowed
 *
 * Steps
 * 1. init updates are sent with topology tables
 * 2. explicit acks are not allowed until syncronization
 * 3. init update will be retransmitted from rtp
 * 4. update will implicitly ack the other init because its allowed to
 * 5. once the first init is acked, neighbors are syncronized
 */

#include "ReliableTransport.h"
#include "eigrp/interface/EigrpInterface.h"
#include "eigrp/interface/AuthHandler.h"
#include "NeighborTable.h"
#include "EigrpPacketBuilder.h"
#include "eigrp/core/Eigrp.h"

#include "processing/PacketBuilder.hpp"
#include "infrastructure/IPPacket.h"

namespace routing::eigrp
{
ReliableTransport::ReliableTransport(EigrpInterface& iface) : iface(iface)
{
    ntable = &iface.ntable;
    auto& base = iface.process;
    af = base.addressFamily;
    as = base.asNumber;
}

ReliableTransport::~ReliableTransport()
{
    auto& tmgr = iface.tmgr;
    for (auto& [seq, pkt] : reliablePackets)
    {
        for (auto& [nbr, info] : pkt.neighbors)
            tmgr.cancelRetransmissionTimer(info);
    }
}

bool ReliableTransport::setupUnicastReliable(Neighbor& neighbor, packet::EigrpHeader& builder)
{
    uint32_t seqNum = builder.getSequence();
    if (seqNum == 0)
        return false;

    uint32_t current = 0;
    auto it = neighbor.reliablePackets.emplace(seqNum, UnicastReliablePacket{builder, neighbor.ipAddress}).first;
    it->second.info.sequence = seqNum;
    current = neighbor.currentReliable.load(std::memory_order_relaxed);
    if (current != 0)
    {
        neighbor.reliableQueue.push_back({seqNum, false});
        return false;
    }

    neighbor.currentReliable.store(seqNum, std::memory_order_release);
    startUnicastReliable(neighbor, it->second, seqNum);
    return true;
}

bool ReliableTransport::setupMulticastReliable(packet::EigrpHeader& builder)
{
    uint32_t seqNum = builder.getSequence();
    if (seqNum == 0)
        return false;

    std::vector<types::IPAddress> conditions;
    for (auto& [ip, nbr] : ntable->neighbors)
    {
        if (nbr.unicast) continue;
        if (nbr.currentReliable.load(std::memory_order_relaxed) != 0)
        {
            conditions.push_back(nbr.ipAddress);
            nbr.activeConditions.insert(seqNum);
            nbr.reliableQueue.push_back({seqNum, true});
        }
        else
        {
            nbr.currentReliable.store(seqNum, std::memory_order_release);
        }
    }

    std::unordered_map<Neighbor*, ReliableInfo> reliableMap;
    for (auto& [ip, nbr] : ntable->neighbors)
    {
        if (nbr.unicast) continue;
        auto it = reliableMap.emplace(&nbr, ReliableInfo{});
        it.first->second.sequence = seqNum;
    }

    auto it = reliablePackets.emplace(seqNum, MulticastReliablePacket{builder, reliableMap});

    if (!conditions.empty())
    {
        sendConditionalHello(conditions, seqNum);
        builder.setFlagCondRecv(true);
    }

    startMulticastReliable(it.first->second, seqNum);
    return true;
}

void ReliableTransport::startMulticastReliable(MulticastReliablePacket& pkt, uint32_t seq)
{
    auto& timer = iface.tmgr;
    for (auto& [nbr, info] : pkt.neighbors)
    {
        if (nbr->currentReliable.load(std::memory_order_relaxed) == seq)
        {
            info.sendTime = std::chrono::steady_clock::now();
            info.retransmissionCount = 0;
            timer.startRetransmissionTimer(nbr, pkt, info, seq);
        }
    }
}

void ReliableTransport::startUnicastReliable(Neighbor& neighbor, UnicastReliablePacket& pkt, uint32_t seq)
{
    pkt.info.sendTime = std::chrono::steady_clock::now();
    pkt.info.retransmissionCount = 0;
    iface.tmgr.startRetransmissionTimer(&neighbor, pkt, seq);
}

void ReliableTransport::sendRetransmission(Neighbor& neighbor, packet::StaticHeader& header)
{
    // Construct and send the retransmission packet
    processing::PacketBuilder retransmissionPacket(iface.currentInterface);
    af == types::AddressFamily::IPv4
        ? infrastructure::ippacket::reserveIpv4(retransmissionPacket)
        : infrastructure::ippacket::reserveIpv6(retransmissionPacket);
    auto* hdr = retransmissionPacket.addHeader(header, packet::HeaderType::EIGRP);
    packet::EigrpHeader eigrp;
    eigrp.setBuffer(hdr->buffer);
    eigrp.setFlagCondRecv(false);

    // The source address is part of the SHA-256 key, so pick it here and use the same one in the IP header (IPv6 EIGRP uses link-local).
    types::IPAddress source = af == types::AddressFamily::IPv4
        ? types::IPAddress(iface.currentInterface->configs.ipv4.getPrimaryAddress().addr)
        : types::IPAddress(iface.currentInterface->configs.ipv6.getLocalAddress().addr);
    if (!iface.auth.signPacket(hdr->buffer, hdr->length, source))
        return;

    auto* interface = iface.currentInterface;
    infrastructure::ippacket::BuildIP build = {
        .iface = interface,
        .packetInfo = retransmissionPacket,
        .destIp = neighbor.ipAddress.raw,
        .sourceIp = source,
        .DSCP = iface.DSCP.load(std::memory_order_relaxed),
        .protocolType = IP_EIGRP
    };

    af == types::AddressFamily::IPv4
        ? infrastructure::ippacket::buildIpv4(build)
        : infrastructure::ippacket::buildIpv6(build);
}

void ReliableTransport::forgetNeighbor(Neighbor& neighbor)
{
    for (auto& [seq, pkt] : reliablePackets)
    {
        auto it = pkt.neighbors.find(&neighbor);
        if (it == pkt.neighbors.end())
            continue;
        iface.tmgr.cancelRetransmissionTimer(it->second);
        pkt.neighbors.erase(it);
    }
}

void ReliableTransport::cancelAllTimers()
{
    for (auto& [seq, pkt] : reliablePackets)
        for (auto& [nbr, info] : pkt.neighbors)
            iface.tmgr.cancelRetransmissionTimer(info);
}

void ReliableTransport::handleRetransmission(Neighbor* neighbor, MulticastReliablePacket& pkt, ReliableInfo& info, uint32_t seq)
{
    // Retrieve the packet information under a shared lock
    auto it = pkt.neighbors.find(neighbor);
    if (it == pkt.neighbors.end()) return;
    auto& pktInfo = it->second;

    // Handle retransmission limit
    if (pktInfo.retransmissionCount >= MAX_RETRANSMISSIONS)
    {
        iface.tmgr.cancelRetransmissionTimer(pktInfo);
        ntable->onDown(*neighbor);
        return;
    }

    if (!pkt.packet.buffer)
    {
        iface.tmgr.cancelRetransmissionTimer(pktInfo);
        return;
    }

    // Resend the packet
    sendRetransmission(*neighbor, pkt.packet);

    // Increment retransmission timer safely
    double newRto = neighbor->srtt.load(std::memory_order_relaxed) + std::max(0.1, 4.0 * neighbor->rttvar.load(std::memory_order_relaxed));
    neighbor->rto.store(std::clamp(newRto, 1.0, 60.0), std::memory_order_release);
    pktInfo.retransmissionCount++;
    pktInfo.sendTime = std::chrono::steady_clock::now();
    iface.tmgr.startRetransmissionTimer(neighbor, pkt, info, seq);
}

void ReliableTransport::handleRetransmission(Neighbor* neighbor, UnicastReliablePacket& pkt, uint32_t seq)
{
    // Handle retransmission limit
    if (pkt.info.retransmissionCount >= MAX_RETRANSMISSIONS)
    {
        iface.tmgr.cancelRetransmissionTimer(pkt.info);
        ntable->onDown(*neighbor);
        return;
    }
    
    if (!pkt.packet.buffer)
    {
        iface.tmgr.cancelRetransmissionTimer(pkt.info);
        return;
    }

    // Resend the packet
    sendRetransmission(*neighbor, pkt.packet);

    // Increment retransmission timer safely
    neighbor->rto.store(std::min(neighbor->rto.load(std::memory_order_relaxed) * 2.0, 60.0), std::memory_order_release);
    pkt.info.retransmissionCount++;
    pkt.info.sendTime = std::chrono::steady_clock::now();
    iface.tmgr.startRetransmissionTimer(neighbor, pkt, seq);
}

uint16_t ReliableTransport::getMtu()
{
    return af == types::AddressFamily::IPv4
        ? iface.currentInterface->configs.ipv4.mtu.load(std::memory_order_relaxed)
        : iface.currentInterface->configs.ipv6.mtu.load(std::memory_order_relaxed);
}

uint32_t ReliableTransport::incrementSequenceNumber() 
{
    uint32_t seq = nextSeq.fetch_add(1, std::memory_order_release);
    if (seq == std::numeric_limits<uint32_t>::max())
        nextSeq.store(1, std::memory_order_relaxed);
    return seq;
}

bool ReliableTransport::verifyNeighborAS(const packet::EigrpHeader& hdr)
{
    return hdr.getAutonomousSystem() == as;
}
} // namespace routing::eigrp
