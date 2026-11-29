// Neighbor.cpp

#include "Neighbor.h"
#include "eigrp/interface/InterfaceTimers.h"
#include "eigrp/interface/EigrpInterface.h"
#include "eigrp/core/Eigrp.h"
#include "interface/Interface.h"

namespace routing::eigrp
{
TLVType Neighbor::getTLVType(EigrpInterface& iface, Version v)
{
    Eigrp& process = iface.process;
    bool isV6 = process.addressFamily == types::AddressFamily::IPv6;
    if (v == Version::LEGACY)
    {
        return isV6
            ? TLVType::LEGACY_V6
            : TLVType::LEGACY_V4;
    }
    else if (process.namedMode)
    {
        return TLVType::WIDE;
    }
    else
    {
        return isV6
            ? TLVType::WIDE
            : TLVType::LEGACY_V4;
    }
}

Neighbor::Neighbor(EigrpInterface& iface, InterfaceTimers& tmgr, const types::IPAddress& ip, Version v, bool unicast)
    : ipAddress(ip), unicast(unicast), version(v), tlvType(getTLVType(iface, v)), iface(iface), tmgr(tmgr)
{
    clear();
    if (!unicast)
        iface.tlvTypes[tlvType].insert(ip);
}

Neighbor::~Neighbor()
{
    setState(State::DOWN);
    if (!unicast)
        iface.tlvTypes[tlvType].erase(ipAddress);
    if (iface.tlvTypes[tlvType].empty())
        iface.tlvTypes.erase(tlvType);

    iface.tmgr.cancelNeighborTimers(*this);
    iface.delGlobalNeighbor(ipAddress);
}

void Neighbor::setState(State newState)
{
    const State old = state.load(std::memory_order_relaxed);
    const bool cameUp = newState == State::UP && old != State::UP;
    const bool wentDown = newState != State::UP && old == State::UP;

    if (cameUp)
        upSince.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_release);
    state.store(newState, std::memory_order_release);

    if (cameUp)
    {
        row = std::make_shared<::show::eigrp::Neighbor>(ipAddress, iface.interfaceKey);
        row->came_up(upSince.load(std::memory_order_relaxed));
        row->neighbor_handle.store(iface.process.stat.neighbors.push_front(row), std::memory_order_relaxed);
        iface.upNeighbors.insert(this);
        publish();
    }
    else if (wentDown)
    {
        iface.process.stat.neighbors.remove(row);
        row.reset();
        iface.upNeighbors.erase(this);
        iface.publishStat();
    }
}

void Neighbor::publish()
{
    if (!row) return;
    row->neighbor_hold.store(holdTime.load(std::memory_order_relaxed), std::memory_order_relaxed);
    row->neighbor_srtt.store(static_cast<uint32_t>(srtt.load(std::memory_order_relaxed) * 1000.0), std::memory_order_relaxed);
    row->neighbor_rto.store(static_cast<uint32_t>(rto.load(std::memory_order_relaxed) * 1000.0), std::memory_order_relaxed);
    row->neighbor_queue_count.store(static_cast<uint32_t>(reliableQueue.size()), std::memory_order_relaxed);
    row->neighbor_sequence.store(lastSeqRecv.load(std::memory_order_relaxed), std::memory_order_relaxed);
    iface.publishStat();
}

void Neighbor::clear()
{
    setState(State::DOWN);

    recvInitSeq.store(0);
    sentInitSeq.store(0);

    holdTimerId.store(0);
    gracefulTimerId.store(0);

    holdTime.store(0);
    isGraceful.store(false);
    secondHello.store(false);

    initComplete.store(false);

    lastSeqRecv.store(0);

    clearReliable();
}

bool Neighbor::pushAck(uint32_t ack)
{
    if (outstandingAcks.contains(ack)) return false;
    ackQueue.push_back(ack);
    outstandingAcks.insert(ack);
    return true;
}

bool Neighbor::popAck(uint32_t& ack)
{
    if (ackQueue.empty()) return false;
    ack = ackQueue.front();
    ackQueue.pop_front();
    outstandingAcks.erase(ack);
    return true;
}

void Neighbor::removeAck(uint32_t ack)
{
    std::erase(ackQueue, ack);
    outstandingAcks.erase(ack);
}

bool Neighbor::hasAck(uint32_t ack)
{
    return outstandingAcks.contains(ack);
}

bool Neighbor::isActive() const noexcept
{
    return state.load() >= State::UP;
}

void Neighbor::clearReliable()
{
    auto& rtp = iface.rtp;
    uint32_t current = currentReliable.load(std::memory_order_relaxed);
    currentReliable.store(0, std::memory_order_release);
    if (current != 0)
    {
        if (reliablePackets.count(current))
        {
            iface.tmgr.cancelRetransmissionTimer(reliablePackets[current].info);
        }
        else if (auto it = rtp.reliablePackets.find(current); it != rtp.reliablePackets.end())
        {
            it->second.neighbors.erase(this);
            if (it->second.neighbors.empty())
                rtp.reliablePackets.erase(current);
        }
    }
    if (!activeConditions.empty())
    {
        for (const auto& condition : activeConditions)
        {
            auto it = rtp.reliablePackets.find(condition);
            if (it == rtp.reliablePackets.end()) continue;
            it->second.neighbors.erase(this);
            if (it->second.neighbors.empty())
                rtp.reliablePackets.erase(it);
        }
    }
    reliableQueue.clear();
    activeConditions.clear();
    receivedConditions.clear();
}
} // namespace routing::eigrp
