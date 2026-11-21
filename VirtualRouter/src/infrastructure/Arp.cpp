// Arp.cpp

#include <algorithm>
#include <Global.h>
#include <VirtualRouter.h>
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/interface/ArpRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"
#include <ByteUtils.hpp>

#include "Arp.h"
#include "RCU.hpp"
#include "interface/Interface.h"
#include "packet/headers/ArpHeader.hpp"
#include "processing/PacketBuilder.hpp"
#include "Ethernet.h"

// TODO: Have the ability to insert entries when shutdown

namespace infrastructure
{
// Constructor: Initiates the ARP object with the given interface
Arp::Arp(interface::Interface& interface)
    : iface(interface),
      configs([&interface]() -> config::ArpRegistry& {
          return interface.configs.getConfigs().get<&config::InterfaceRegistry::ARP>().get();
      }()),
      global(interface.getVRF()->getGlobal()),
      scheduler(interface.getScheduler().ref())
{
#ifdef DEBUG
    if (interface.getVRF()->getGlobal().routingEnabled)
        initiateArp();
#else
    initiateArp();
#endif
}

void Arp::refresh()
{
    scheduler.post([&] {
        clear();
        initiateArp();
    });
}

void Arp::initiateArp()
{
    interface::InterfaceKey localKey = iface.configs.key;
    iface.getVRF()->getConfigs().get<&config::VrfRegistry::ARP_STATIC_ENTRY>().readEach(
        [&](const config::VrfStaticArpEntry& entry)
        {
            const auto& key = entry.key;
            if (localKey == key.value_or(localKey))
                addStaticArpEntry(entry.address, entry.mac);
        }
    );

    // The interface's own addresses are rows of the table too: they resolve to its own MAC and never age.
    const types::Mac ownMac = iface.configs.getMac();
    if (const types::IPv4Prefix primary = iface.configs.ipv4.getPrimaryPrefix(); primary.addr)
        addArpEntry(types::IPv4Address(primary.addr), ownMac);
    for (const types::IPv4Prefix& secondary : iface.configs.ipv4.getSecondaryPrefixList(true))
        addArpEntry(types::IPv4Address(secondary.addr), ownMac);
    running.store(true, std::memory_order_release);
}

// Destructor
Arp::~Arp()
{
    scheduler.release();
    clear();
}

// Shutdown method
void Arp::shutdown()
{
    running.store(false, std::memory_order_release);
    scheduler.post([&]{ clear(); });
}

void Arp::clear()
{
    std::vector<uint32_t> cached;
    for (auto& [ip, entry] : arpCache) cached.push_back(ip);

    // Clear resources
    for (uint32_t ip : cached)
        dropEntry(types::IPv4Address(ip));
    arpTable.clear();
    incompletes = 0;
}

bool Arp::isShutdown()
{
    return !running.load(std::memory_order_relaxed);
}

void Arp::addArpEntry(types::IPv4Address targetIp, types::Mac targetMac, bool proxy)
{
    if (proxy)
    {
        proxyTable[targetIp] = targetMac;
    }
    else
    {
        // A fresh entry replaces whatever was cached, timers and queued packets included.
        dropEntry(targetIp);
        ArpCacheEntry& entry = ensureEntry(targetIp);
        entry.macAddress.store(targetMac, std::memory_order_relaxed);
        entry.status.store(ArpCacheStatus::COMPLETE, std::memory_order_relaxed);

        // Add to table
        arpTable.insertOrAssign(targetIp, targetMac);
    }
}

void Arp::addStaticArpEntry(types::IPv4Address targetIp, types::Mac targetMac, bool proxy)
{
    scheduler.post([this, targetIp, targetMac, proxy]{
        addArpEntry(targetIp, targetMac, proxy);
    });
}

void Arp::removeStaticArpEntry(types::IPv4Address targetIp, bool proxy)
{
    scheduler.post([this, targetIp, proxy]{
        removeArpEntry(targetIp, proxy);
    });
}

void Arp::completeArpEntry(ArpCacheEntry& cache, types::Mac targetMac)
{
    const types::IPv4Address ip = cache.ip;

    auto now = std::chrono::steady_clock::now();

    if (cache.state() == ArpCacheStatus::COMPLETE && global.getConfigs().get<&config::GlobalRegistry::IP_STICKY_ARP>().load())
        return;

    // Cancel old timer if already present
    if (cache.expireTimerId) scheduler.cancel(cache.expireTimerId);
    if (cache.requestTimerId) scheduler.cancel(cache.requestTimerId);

    if (cache.state() == ArpCacheStatus::INCOMPLETE && incompletes != 0)
        --incompletes;

    // Build the entry
    cache.status.store(ArpCacheStatus::COMPLETE, std::memory_order_relaxed);
    cache.macAddress.store(targetMac, std::memory_order_relaxed);
    cache.learned.store(now.time_since_epoch().count(), std::memory_order_relaxed);
    cache.retries = 0;
    cache.expiryTime = now + std::chrono::seconds(configs.get<&config::ArpRegistry::TIMEOUT>().load());

    // Update the data-plane table
    arpTable.insertOrAssign(ip, targetMac);
    cache.renewalTime = now + std::chrono::seconds((configs.get<&config::ArpRegistry::TIMEOUT>().load() * 8) / 10); // Renewal is 80 percent

    // Refresh vs expire logic
    cache.requestTimerId = scheduler.postAfter(
        cache.renewalTime,
        [this, ip](uint32_t) { renewArpEntry(ip); }
    );

    cache.expireTimerId = scheduler.postAfter(
        cache.expiryTime,
        [this, ip](uint32_t) { removeArpEntry(ip); }
    );

    processQueuedPackets(ip, targetMac);
}

void Arp::renewArpEntry(types::IPv4Address ip)
{
    if (ArpCacheEntry* entry = findEntry(ip))
    {
        entry->requestTimerId = 0;
        sendRequest(ip, *entry);
    }
}

void Arp::removeArpEntry(types::IPv4Address ip, bool proxy)
{
    if (proxy)
    {
        proxyTable.erase(ip);
    }
    else
    {
        dropEntry(ip);
        arpTable.erase(ip);
    }
}

Arp::ArpCacheEntry::ArpCacheEntry(types::IPv4Address address, interface::InterfaceKey iface) : ip(address), ifKey(iface) {}

Arp::ArpCacheEntry::~ArpCacheEntry() = default;

Arp::ArpCacheEntry* Arp::findEntry(types::IPv4Address ip) const
{
    return arpCache.get(ip.addr).value_or(nullptr);
}

Arp::ArpCacheEntry& Arp::ensureEntry(types::IPv4Address ip)
{
    if (ArpCacheEntry* entry = findEntry(ip)) return *entry;
    auto* entry = new ArpCacheEntry(ip, iface.configs.key);
    arpCache.insert(ip.addr, entry);
    return *entry;
}

void Arp::dropEntry(types::IPv4Address ip)
{
    ArpCacheEntry* entry = findEntry(ip);
    if (!entry) return;
    if (entry->expireTimerId) scheduler.cancel(entry->expireTimerId);
    if (entry->requestTimerId) scheduler.cancel(entry->requestTimerId);
    if (!arpCache.erase(ip.addr)) return;
    // Queued packets hold TX frames, so they are released now, while the interface is alive; shows never read them.
    std::queue<processing::PacketBuilder>().swap(entry->queue);
    // The rest is retired, not deleted: a show may be reading it under its guard.
    utils::RCU::retireObject(entry);
}

// Get MAC address for the given ip
bool Arp::getMac(uint8_t* out, types::IPv4Address targetIp)
{
    const std::optional<types::Mac> mac = arpTable.get(targetIp);
    if (!mac)
        return false;
    utils::write<uint64_t, 6>(out, mac->mac);
    return true;
}

// Enqueue a packet for ARP resolution and send once resolved
void Arp::resolveAndSend(types::IPv4Address targetIp, processing::PacketBuilder& packetToSend)
{
    if (!global.getConfigs().get<&config::GlobalRegistry::IP_ARP_INCOMPLETE>().load())
        return;

    bool cached = findEntry(targetIp) != nullptr;

    // Entry limit enforcement, only enforce if a new entry is required
    if (!cached)
    {
        auto incompleteEntries = global.getConfigs().get<&config::GlobalRegistry::IP_ARP_INCOMPLETE_ENTRIES>();
        if (incompleteEntries.hasValue() && incompletes >= incompleteEntries.load())
            return; // Too many incomplete entries
    }

    // Make new entry if not already made
    ArpCacheEntry& cache = ensureEntry(targetIp);

    auto& queue = cache.queue;

    if (cache.state() == ArpCacheStatus::COMPLETE)
    {
        sendQueuedPacket(packetToSend, cache.mac());
        return;
    } 

    // Enforce queue size limit from global config
    if (queue.size() < global.getConfigs().get<&config::GlobalRegistry::IP_ARP_QUEUE>().load())
    {
        queue.push(std::move(packetToSend));
    }

    if (!cached) incompletes++;

    sendRequest(targetIp, cache);
}

// Send an ARP request for the given IP
void Arp::sendRequest(types::IPv4Address targetIp, ArpCacheEntry& cache)
{
    if (cache.requestTimerId) return; // Request already active
    scheduleRequest(targetIp, cache);
}

// Method to receive ARP reply
void Arp::receiveReply(const packet::ArpHeader& receivedReply)
{
    const uint8_t* mac = receivedReply.getSenderHwAddr();
    types::IPv4Address senderIp = receivedReply.getSenderIpAddr();
    types::IPv4Address targetIp = receivedReply.getTargetIpAddr();

    // Ignore gratuitous ARP if disabled
    bool garp = senderIp == targetIp;
    if (garp && (!global.getConfigs().get<&config::GlobalRegistry::IP_ARP_GRATUITOUS>().load() ||
        !running.load(std::memory_order_relaxed) || !global.routingEnabled ||
        std::memcmp(mac, ETHERNET_MAC_BROADCAST, 6) == 0))
        return;

    if (ArpCacheEntry* cache = findEntry(senderIp))
    {
        if (cache->state() == ArpCacheStatus::COMPLETE &&
            global.getConfigs().get<&config::GlobalRegistry::IP_STICKY_ARP>().load())
            return;

        completeArpEntry(*cache, utils::read<uint64_t, 6>(mac));
    }
    else if (garp)
    {
        completeArpEntry(ensureEntry(senderIp), utils::read<uint64_t, 6>(mac));
    }
    else return;
}

void Arp::receiveRequest(const packet::ArpHeader& request, types::Mac sourceMac)
{
    types::IPv4Address targetIp = request.raw->targetIpAddress;
    types::IPv4Address senderIp = request.raw->senderIpAddress;

    if (configs.get<&config::ArpRegistry::AUTHORIZED>().load() && !findEntry(senderIp))
        return;

    // Drop invalid request (e.g., 0.0.0.0 or identical source/target)
    if (targetIp.addr == 0 || targetIp == senderIp)
        return;

    bool isLocal = false;
    bool isProxy = false;

    if (iface.configs.ipv4.comparePrimaryAddress(request.raw->targetIpAddress))
    {
        isLocal = true;
    }
    else if (global.getConfigs().get<&config::GlobalRegistry::IP_ARP_PROXY>().load())
    {
        if (auto proxyIt = proxyTable.find(request.raw->targetIpAddress); proxyIt != proxyTable.end())
        {
            isProxy = true; // Static proxy entry
        }
        else
        {
            utils::RCU::Guard g;
            core::RibEntry<uint32_t>* entry = iface.getVRF()->getRib().lookup(targetIp.addr, g);
            if (entry && !entry->hasNextHopInterface(iface.configs.key.getId()) && entry->prefix != 0)
            {
                isProxy = true;
            }
        }
    }

    if (!isLocal && !isProxy)
        return; // Not for us

    processing::PacketBuilder reply(&iface);
    arpReply(reply, sourceMac, request.getTargetIpAddr(), request.getSenderIpAddr());
}

void Arp::processQueuedPackets(types::IPv4Address targetIp, types::Mac macAddress)
{
    ArpCacheEntry* entry = findEntry(targetIp);
    if (!entry)
        return;

    auto& packets = entry->queue;

    while (!packets.empty())
    {
        sendQueuedPacket(packets.front(), macAddress);
        packets.pop();
    }
}

void Arp::sendQueuedPacket(processing::PacketBuilder& pkt, types::Mac mac)
{
    auto current = pkt.previewNextBuildHeader();
    if (!current) return;

    // Continue building next header
    switch (current->type)
    {
        //TODO add more headers
        case packet::HeaderType::ETHERNET:
            ethernet::build(&iface, pkt, mac, ETHERNET_IPV4);
            break;
        default:
            return;
    }
}

void Arp::scheduleRequest(types::IPv4Address targetIp, ArpCacheEntry& entry)
{
    if (!running.load(std::memory_order_relaxed) || !global.routingEnabled) return;

    uint32_t interval;
    uint32_t maxRetries;
    if (entry.state() == ArpCacheStatus::INCOMPLETE)
    {
        interval = 1; // 1-second retransmit interval for initial ARP resolution
        maxRetries = global.getConfigs().get<&config::GlobalRegistry::IP_ARP_INCOMPLETE_RETRY>().load();
    }
    else
    {
        interval = configs.get<&config::ArpRegistry::PROBE_INTERVAL>().load();
        maxRetries = configs.get<&config::ArpRegistry::PROBE_COUNT>().load();
    }

    entry.retries++;

    if (entry.retries > maxRetries)
    {
        removeArpEntry(targetIp);
        return;
    }

    // Send the ARP request
    processing::PacketBuilder arpReq(&iface);
    arpRequest(arpReq, iface.configs.ipv4.getPrimaryAddress(), targetIp);

    // Schedule next retry
    entry.requestTimerId = scheduler.postAfter(
        std::chrono::steady_clock::now() + std::chrono::seconds(interval),
        [this, targetIp](uint32_t) {
            if (ArpCacheEntry* entry = findEntry(targetIp))
            {
                entry->requestTimerId = 0;
                scheduleRequest(targetIp, *entry);
            }
        }
    );
}

// Method to send an ARP reply
void Arp::sendReply(types::Mac targetMac, types::IPv4Address targetIp)
{
    if (iface.shutdownFlag.load(std::memory_order_relaxed)) return;

    processing::PacketBuilder replyPacket(&iface);
    arpReply(replyPacket, targetMac, iface.configs.ipv4.getPrimaryAddress(), targetIp);
}

// Creates and sends an ARP request packet
void Arp::arpRequest(processing::PacketBuilder& packet, types::IPv4Address sourceIp, types::IPv4Address targetIp)
{
    ethernet::reserve(packet);
    packet.reserveHeader(packet::HeaderType::ARP, packet::ArpHeader::fixedSize);

    packet::ArpHeader arp;
    arp.setBuffer(packet.nextBuildHeader()->buffer);

    arp.setHardwareType(ARP_HARDWARE_ETHERNET);
    arp.setProtocolType(ETHERNET_IPV4);
    arp.setHardwareSize(0x06);
    arp.setProtocolSize(0x04);
    arp.setOpcode(ARP_OPCODE_REQUEST);
    arp.setSenderHwAddr(iface.configs.getMac());
    arp.setSenderIpAddr(sourceIp.addr);
    std::memcpy(arp.raw->targetHardwareAddress, ETHERNET_MAC_BROADCAST, 6);
    arp.setTargetIpAddr(targetIp.addr);

    ethernet::build(&iface, packet, utils::read<uint64_t, 6>(ETHERNET_MAC_BROADCAST), ETHERNET_ARP);
}

// Creates and sends an ARP reply packet
void Arp::arpReply(processing::PacketBuilder& packet, types::Mac targetMac, types::IPv4Address sourceIp, types::IPv4Address targetIp)
{
    ethernet::reserve(packet);
    packet.reserveHeader(packet::HeaderType::ARP, packet::ArpHeader::fixedSize);

    packet::ArpHeader arp;
    arp.setBuffer(packet.nextBuildHeader()->buffer);

    arp.setHardwareType(ARP_HARDWARE_ETHERNET);
    arp.setProtocolType(ETHERNET_IPV4);
    arp.setHardwareSize(0x06);
    arp.setProtocolSize(0x04);
    arp.setOpcode(ARP_OPCODE_REPLY);
    arp.setSenderHwAddr(iface.configs.getMac());
    arp.setSenderIpAddr(sourceIp.addr);
    arp.setTargetHwAddr(targetMac);
    arp.setTargetIpAddr(targetIp.addr);

    ethernet::build(&iface, packet, targetMac, ETHERNET_ARP);
}
} // namespace infrastructure
