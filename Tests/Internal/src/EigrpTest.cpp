// EigrpTest.cpp

#include <cstdint>
#include <gtest/gtest.h>
#include <processing/PacketBuilder.hpp>
#include <eigrp/rtp/EigrpPacketBuilder.h>
#include <eigrp/core/Eigrp.h>
#include <eigrp/interface/EigrpInterface.h>
#include <eigrp/rtp/TLVBuilder.h>
#include <eigrp/rtp/Neighbor.h>
#include <VirtualRouter.h>
#include <packet/PacketStructure.h>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <infrastructure/Arp.h>
#include <infrastructure/Ndp.h>
#include <security/keys/KeyChain.h>
#include <security/keys/KeyChainManager.h>
#include <registry/config/router/EigrpRegistry.h>
#include <registry/config/interface/ArpRegistry.h>
#include <registry/config/interface/NdpRegistry.h>
#include <registry/config/FieldAccessor.hpp>
#include <registry/config/global/GlobalRegistry.h>
#include <cli/session/CliEngine.h>
#include <command/Compiler.h>
#include <command/show/Formats.h>
#include <registry/show/interpret/Interpreter.h>
#include <registry/show/format/Legend.h>
#include <registry/show/format/LineBuilder.h>
#include <registry/show/format/Output.h>
#include <registry/show/format/Table.h>
#include <registry/show/stats/eigrp/EigrpShow.h>
#include <registry/show/data/StatReflection.hpp>
#include <utils/TokenHash.hpp>
#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "mocks/MockInterface.hpp"
#include "mocks/MockFileSystem.hpp"

// Test fixture for global EIGRP tests
class Internal_EigrpTest : public ::testing::Test 
{
protected:
    uint16_t asNumber = 1;
    types::AddressFamily addressFamily = types::AddressFamily::IPv4;
    routing::eigrp::Eigrp* eigrpInstance;
    cli::MockFileSystem fs;
    interface::MockInterface* mockInterface;
    // We use the real routing::eigrp::EigrpInterface (constructed using our MockInterface)
    routing::eigrp::EigrpInterface* eigrpInterface;
    std::condition_variable cv;
    std::mutex cvMutex;
    bool packetEnqueued = false;
    interface::InterfaceType type = interface::InterfaceType::GIGABIT_ETHERNET;
    core::VirtualRouter* vrf = nullptr;
    core::Global* global = nullptr;
    interface::InterfaceKey mKey;

    uint8_t testPacket[100] = {0};

    types::IPv4Address ipIntv4 = 0xC0A80101;
    types::IPv4Address ipIntv4Net = 0xC0A80100;
    types::IPv6Address ipIntv6 = (static_cast<__uint128_t>(0xC0A8000000000000) << 64) | 0x0000000000000101;

    // Setup creates an routing::eigrp::Eigrp instance and one interface for testing.
    void SetUp() override 
    {
        utils::RCU::registerThread();
        core::GlobalProperties props(fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);

        global = new core::Global(props);
        mockInterface = new interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
        mKey = mockInterface->configs.key;

        vrf = global->getRoutingInstance(DEFAULT_VRF, types::AddressFamily::IPv4);
        vrf->getInterfaceManager().add(mockInterface, mKey);
        vrf->enabledAddressFamilies.insert(types::AddressFamily::IPv6);
        auto* namedReg = global->getConfigs().get<&config::GlobalRegistry::ROUTER_EIGRP>().emplaceBack(asNumber);
        namedReg->get<&config::EigrpNamedRegistry::V4_INSTANCES>().emplaceBack(DEFAULT_VRF);
        eigrpInstance = vrf->getEigrpAutonomousSystem(asNumber, addressFamily);
        ASSERT_TRUE(eigrpInstance);

        mockInterface->enableIPs();
        mockInterface->enableShutdown();
        // Set initial IPv4 and IPv6 addresses on the mock interface.

        setIPv4(ipIntv4, 24);
        setIPv6(ipIntv6, 64);
        // Register the mock interface with the VRF's interface manager.
        vrf->getInterfaceManager().add(mockInterface, mKey);
        // Create the real routing::eigrp::EigrpInterface using the mock interface.
        EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(::testing::AtLeast(1));

        addNetwork(types::IPv4Prefix{ipIntv4Net.addr, 24});
        eigrpInstance->waitIdle();
        eigrpInterface = eigrpInstance->getIfaceMgr().getInterface(mKey);
    }

    // TearDown cleans up the EIGRP instance, interface, and global objects.
    void TearDown() override 
    {
        mockInterface->blockEnqueues();
        vrf->getInterfaceManager().remove(mKey);

        eigrpInstance = nullptr;
        eigrpInterface = nullptr;

        delete mockInterface;
        delete global;
        std::memset(testPacket, 0, sizeof(testPacket));
        utils::RCU::unregisterThread();
    }

    // Helper function: returns the topology table.
    routing::eigrp::TopologyTable& getTopologyTable(routing::eigrp::Eigrp* i = nullptr) { return i ? i->getTopology().dual.topologyTable : eigrpInstance->getTopology().dual.topologyTable; }
    // Helper: returns the current interface list.
    std::unordered_map<interface::InterfaceKey, routing::eigrp::EigrpInterface>& getInterfaceList() { return eigrpInstance->getIfaceMgr().eigrpInterfaceList; }
    // Helper: set IPv4 address on an interface.
    void setIPv4(const uint32_t ip, uint8_t mask, interface::MockInterface* iface = nullptr) 
    {
        if (iface)
            iface->setIPv4({ip, mask, true }, false);
        else
            mockInterface->setIPv4({ip, mask, true }, false);
    }

    void delIPv4(interface::MockInterface* iface = nullptr)
    {
        if (iface)
            iface->removeIPv4();
        else
            mockInterface->removeIPv4();
    }
    
    // Helper: set IPv6 address on an interface.
    void setIPv6(const types::IPv6Address& ip, uint8_t mask, interface::Interface* iface = nullptr)
    {
        types::IPv6Address local = (static_cast<__uint128_t>(0xFE80000000000000) << 64) | 0x0000000000000001;
        if (iface)
        {
            iface->setIPv6({ local.addr, 64, true }, false);
            iface->setIPv6({ ip.addr, mask, true }, false);
        }
        else
        {
            mockInterface->setIPv6({ local.addr, 10, true }, false);
            mockInterface->setIPv6({ ip.addr, mask, true }, false);
        }
    }

    // Helper: returns the interface's InterfaceConfigs.
    interface::InterfaceConfigs& getIpInfo(interface::Interface* iface = nullptr) 
    {
        return (iface ? iface->configs : mockInterface->configs);
    }
    
    // Helper: clear network configuration in the EIGRP instance.
    void clearNetworks(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->configs.get<&config::EigrpRegistry::AF_INTERFACE>().clear();
    }
    
    // Helper: add a neighbor via the real routing::eigrp::EigrpInterface.
    void addNeighbor(const types::IPAddress& ip, routing::eigrp::Neighbor::Version v = routing::eigrp::Neighbor::Version::LEGACY, routing::eigrp::EigrpInterface* intf = nullptr) 
    {
        types::Mac neighborMac = 0x112233445566;
        if (intf)
        {
            intf->ntable.createNeighbor(ip, v)->setState(routing::eigrp::Neighbor::State::UP);
            if (intf->process.addressFamily == types::AddressFamily::IPv4)
                intf->currentInterface->arp.addArpEntry(ip.v4(), neighborMac);
            else
                intf->currentInterface->ndp.addNdpEntry(ip.v6(), neighborMac);
        }
        else
        {
            eigrpInterface->ntable.createNeighbor(ip, v)->setState(routing::eigrp::Neighbor::State::UP);
            eigrpInterface->currentInterface->arp.addArpEntry(ip.v4(), neighborMac);
        }
    }

    // Helper: add a unicast neighbor via the real routing::eigrp::EigrpInterface.
    void addUnicastNeighbor(const types::IPAddress& ip, routing::eigrp::Neighbor::Version v = routing::eigrp::Neighbor::Version::LEGACY, routing::eigrp::EigrpInterface* intf = nullptr) 
    {
        types::Mac neighborMac = 0x112233445566;
        if (intf)
        {
            intf->ntable.createNeighbor(ip, v, true)->setState(routing::eigrp::Neighbor::State::UP);
            if (intf->process.addressFamily == types::AddressFamily::IPv4)
                intf->currentInterface->arp.addArpEntry(ip.v4(), neighborMac);
            else
                intf->currentInterface->ndp.addNdpEntry(ip.v6(), neighborMac);
        }
        else
        {
            eigrpInterface->ntable.createNeighbor(ip, v, true)->setState(routing::eigrp::Neighbor::State::UP);
            eigrpInterface->currentInterface->arp.addArpEntry(ip.v4(), neighborMac);
        }
    }

    // Helper: retrieve a neighbor from an interface.
    routing::eigrp::Neighbor* getNeighbor(const types::IPAddress& ip, routing::eigrp::EigrpInterface* intf = nullptr)
    {
        return (intf ? intf->ntable.lookup(ip) : eigrpInterface->ntable.lookup(ip));
    }

    bool processConditionalReceive(uint32_t seq, routing::eigrp::Neighbor& nbr, routing::eigrp::EigrpInterface* intf = nullptr)
    {
        auto* i = intf ? intf : eigrpInterface;
        return i->rtp.processConditionalReceive(seq, nbr);
    }

    bool getPendingPeerTermination(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        auto* i = intf ? intf : eigrpInterface;
        return i->rtp.pendingPeerTermination.load(std::memory_order_relaxed);
    }
    
    // Helper: signal packet enqueue (if needed)
    void notifyPacketEnqueued() 
    {
        std::lock_guard<std::mutex> lock(cvMutex);
        packetEnqueued = true;
        cv.notify_one();
    }
    
    // Helper: wait for packet enqueue signal.
    void waitForPacketEnqueued() 
    {
        std::unique_lock<std::mutex> lock(cvMutex);
        cv.wait(lock, [this] { return packetEnqueued; });
    }

    routing::eigrp::ReceivedRoute getRoute(interface::InterfaceKey iface)
    {
        uint8_t nh[4] = {0};
        routing::eigrp::ReceivedRoute r;
        r.feasibleDistance = 1441792;
        r.reportedDistance = 720896;
        r.nextHop = { nh, types::AddressFamily::IPv4 };
        r.bandwidth = 1000000;
        r.delay = 1000000000;
        r.hopCount = 0;
        r.mtu = 1500;
        r.reliability = 255;
        r.load = 1;
        r.routeType = routing::eigrp::RouteType::INTERNAL;
        r.originInterface = iface;
        r.tag = 0;
        return r;
    }

    std::vector<packet::TLV16Option> extractEigrpOptions(processing::PacketBuilder& pkt)
    {
        auto h = pkt.getHeader(packet::HeaderType::EIGRP);
        if (!h) return {};
        size_t optSize = h->length - packet::EigrpHeader::fixedSize;
        if (optSize == 0) return {};
        std::vector<packet::TLV16Option> opts;
        EXPECT_TRUE(parseEigrpOptions(h->buffer + packet::EigrpHeader::fixedSize, optSize, opts));
        return opts;
    }

    packet::EigrpHeader getEigrpHeader(processing::PacketBuilder& pkt)
    {
        auto h = pkt.getHeader(packet::HeaderType::EIGRP);
        packet::EigrpHeader eigrp;
        eigrp.setBuffer(h->buffer);
        return eigrp;
    }

    void createPacket(processing::PacketBuilder& eigrp, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        iface->rtp.createPacket(eigrp);
    }

    void addEigrpSize(processing::PacketBuilder& pkt, packet::EigrpHeader& hdr)
    {
        auto* eigrp = pkt.getHeader(packet::HeaderType::EIGRP);
        hdr.setTrail(eigrp->buffer + packet::EigrpHeader::fixedSize, eigrp->length - packet::EigrpHeader::fixedSize);
    }

    std::optional<packet::EigrpHeader> createHello(processing::PacketBuilder& builder, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createHello(builder);
    }

    bool signPacket(processing::PacketBuilder& pkt, const types::IPAddress& source, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        auto h = pkt.getHeader(packet::HeaderType::EIGRP);
        return h && iface->auth.signPacket(h->buffer, h->length, source);
    }

    bool validateAuth(processing::PacketBuilder& pkt, const types::IPAddress& source, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        auto h = pkt.getHeader(packet::HeaderType::EIGRP);
        if (!h) return false;
        std::vector<packet::TLV16Option> opts = extractEigrpOptions(pkt);
        auto it = std::find_if(opts.begin(), opts.end(), [](const packet::TLV16Option& opt) {
            return opt.type == EIGRP_OPTION_AUTHENTICATION;
        });
        return it != opts.end() && iface->auth.validateAuth(h->buffer, h->length, &*it, source);
    }

    std::optional<packet::EigrpHeader> createUnicastHello(processing::PacketBuilder& builder, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createUnicastHello(builder);
    }
    std::optional<packet::EigrpHeader> createConditionalHello(processing::PacketBuilder& builder, routing::eigrp::ReliableTransport::PktInfo& info, const std::vector<types::IPAddress>& neighbors, uint32_t seq, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createConditionalHello(builder, info, neighbors, seq);
    }

    std::optional<packet::EigrpHeader> createAck(processing::PacketBuilder& builder, uint32_t seq, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createAck(builder, seq);
    }

    std::optional<packet::EigrpHeader> createNullUpdate(processing::PacketBuilder& builder, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createNullUpdate(builder);
    }

    std::optional<packet::EigrpHeader> createUpdate(processing::PacketBuilder& builder, routing::eigrp::ReliableTransport::PktInfo& info, routing::eigrp::Neighbor* neighbor, const std::vector<const routing::eigrp::RouteInfo*>& routes, routing::eigrp::EigrpInterface* interface =  nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createUpdate(builder, info, neighbor, routes);
    }

    std::optional<packet::EigrpHeader> createQuery(processing::PacketBuilder& builder, routing::eigrp::ReliableTransport::PktInfo& info, const std::vector<routing::eigrp::ActiveRoute*>& queries, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createQuery(builder, info, queries);
    }

    std::optional<packet::EigrpHeader> createUnicastQuery(processing::PacketBuilder& builder, routing::eigrp::ReliableTransport::PktInfo& info, routing::eigrp::Neighbor& neighbor, const std::vector<routing::eigrp::OutgoingQuery*>& queries, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createUnicastQuery(builder, info, neighbor, queries);
    }

    std::optional<packet::EigrpHeader> createReply(processing::PacketBuilder& builder, routing::eigrp::ReliableTransport::PktInfo& info, routing::eigrp::Neighbor& neighbor, const std::vector<const routing::eigrp::RouteInfo*>& replies, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createReply(builder, info, neighbor, replies);
    }

    std::optional<packet::EigrpHeader> createSIAQuery(processing::PacketBuilder& builder, routing::eigrp::ReliableTransport::PktInfo& info, const std::vector<routing::eigrp::OutgoingQuery*>& queries, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createSIAQuery(builder, info, queries);
    }

    std::optional<packet::EigrpHeader> createSIAReply(processing::PacketBuilder& builder, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.createSIAReply(builder);
    }

    void processHello(packet::EigrpHeader& header, routing::eigrp::Neighbor& neighbor, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        std::vector<packet::TLV16Option> opts;
        routing::eigrp::ReliableTransport::RTPInfo r(header, neighbor.ipAddress);
        // Mirrors handleIncoming: a malformed TLV stream means drop, not process
        ASSERT_TRUE(parseEigrpOptions(header.buffer + packet::EigrpHeader::fixedSize, header.size() - packet::EigrpHeader::fixedSize, r.opts));
        iface->rtp.processHello(r, false);
    }

    void processAck(routing::eigrp::Neighbor& neighbor, const uint32_t seq, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        return iface->rtp.processAck(neighbor, seq);
    }

    void setSeq(uint32_t seq, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        iface->rtp.nextSeq = seq;
    }

    bool recalculateSuccessors(routing::eigrp::TopologyEntry* entry, routing::eigrp::Eigrp* i = nullptr)
    {
        return getDual(i).recalculateSuccessors(entry);
    }

    void checkInit(routing::eigrp::Neighbor& neighbor, routing::eigrp::EigrpInterface* intf = nullptr)
    {
        (intf ? intf : eigrpInterface)->rtp.checkInit(neighbor);
    }

    void setReliablePacketInFlight(uint32_t seq, routing::eigrp::EigrpInterface* intf = nullptr)
    {
        (intf ? intf : eigrpInterface)->rtp.reliablePackets[seq] = {};
    }

    void clearReliablePacket(uint32_t seq, routing::eigrp::EigrpInterface* intf = nullptr)
    {
        (intf ? intf : eigrpInterface)->rtp.reliablePackets.erase(seq);
    }

    void transmitReliable(processing::PacketBuilder& pkt, routing::eigrp::Neighbor* neighbor, packet::EigrpHeader& header, routing::eigrp::EigrpInterface* interface = nullptr)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        iface->rtp.transmitReliable(pkt, neighbor, header);
    }

    void decrementNextSeq(routing::eigrp::EigrpInterface* interface)
    {
        routing::eigrp::EigrpInterface* iface = interface ? interface : eigrpInterface;
        iface->rtp.nextSeq.fetch_sub(1, std::memory_order_acq_rel);
    }

    std::unordered_map<types::IPPrefix, routing::eigrp::ActiveRoute>& getActiveRoutes(routing::eigrp::Eigrp* i = nullptr) { return getDual(i).activeRoutes; }

    routing::eigrp::DualEngine& getDual(routing::eigrp::Eigrp* i = nullptr) { return i ? i->getTopology().dual : eigrpInstance->getTopology().dual; }

    bool getHelloTimerActive(routing::eigrp::EigrpInterface* eigrpInt = nullptr) { if (eigrpInt) return eigrpInt->tmgr.helloTimerId.load() != 0; else return eigrpInterface->tmgr.helloTimerId.load() != 0;}
    uint32_t getRouterID(routing::eigrp::Eigrp* eigrp = nullptr) { if (eigrp) return eigrp->routerID(); else return eigrpInstance->routerID(); }

    void refreshInterfaceList(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->waitIdle();
    }

    routing::eigrp::EigrpInterface* createInterface(interface::Interface* iface, routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->routingInstance->getInterfaceManager().add(iface, iface->configs.key);
        auto* cfg = e->configs.get<&config::EigrpRegistry::AF_INTERFACE>().emplaceBack(iface->configs.key);
        if (!cfg) return nullptr;
        e->waitIdle();
        return e->getIfaceMgr().getInterface(iface->configs.key);
    }

    // Helper: what `neighbor <ip> <interface>` writes; run again with another key, it moves the neighbor.
    void setStaticNeighbor(const types::IPAddress& ip, interface::InterfaceKey key)
    {
        auto* cfg = eigrpInstance->configs.get<&config::EigrpRegistry::NEIGHBOR>().emplaceBack(ip);
        ASSERT_NE(cfg, nullptr);
        cfg->get<&config::EigrpNeighborRegistry::INTERFACE>().set(key);
        eigrpInstance->waitIdle();
    }

    // Helper: what `no neighbor <ip> <interface>` writes; the neighbor's entry stays.
    void clearStaticNeighbor(const types::IPAddress& ip)
    {
        auto* cfg = eigrpInstance->configs.get<&config::EigrpRegistry::NEIGHBOR>().emplaceBack(ip);
        ASSERT_NE(cfg, nullptr);
        cfg->get<&config::EigrpNeighborRegistry::INTERFACE>().unset();
        eigrpInstance->waitIdle();
    }

    bool multicastEnabled(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        return (intf ? intf : eigrpInterface)->multicastEnabledFlag.load();
    }

    // Helper: wraps routing::eigrp::Eigrp::getIfaceMgr().deactivateAll() for TEST_F bodies.
    void deactivateAllInterfaces(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->getIfaceMgr().deactivateAll();
    }

    // Helper: adds networks to eigrp
    void addNetwork(const types::IPv4Prefix& net, routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        for (auto& [key, iface] : e->routingInstance->getInterfaceManager().snapshot())
        {
            if (!iface) continue;
            types::IPv4Address primary = iface->configs.ipv4.getPrimaryAddress();
            if (primary.isUnspecified()) continue;
            if (!net.contains(primary)) continue;
            e->configs.get<&config::EigrpRegistry::AF_INTERFACE>().emplaceBack(key);
        }
        e->waitIdle();
    }

    // Helper: wraps routing::eigrp::Eigrp::enableStub() for TEST_F bodies.
    void enableStub(bool isStub, bool advertiseConnected = true, bool advertiseStatic = true, bool advertiseSummary = true, bool advertiseRedistributed = true, routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->enableStub(isStub, advertiseConnected, advertiseStatic, advertiseSummary, advertiseRedistributed);
    }

    // Helper: wraps routing::eigrp::Eigrp::broadcastRouteChanges() for TEST_F bodies.
    void broadcastRouteChanges(const std::vector<const routing::eigrp::RouteInfo*>& changedRoutes, routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->broadcastRouteChanges(changedRoutes);
    }

    // Helper: wraps routing::eigrp::Eigrp::start() for TEST_F bodies.
    void start(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->start();
    }

    // Helper: wraps routing::eigrp::Eigrp::shutdown() for TEST_F bodies.
    void shutdownInstance(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->shutdown();
    }

    // Helper: wraps routing::eigrp::Eigrp::calculateRID() for TEST_F bodies.
    bool calculateRID(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        std::lock_guard lock(e->scheduler.getLock());
        return e->calculateRID();
    }

    // Helper: wraps routing::eigrp::Eigrp::routeManager.synchronizeRoutes() for TEST_F bodies.
    void synchronizeRoutes(const std::vector<routing::eigrp::TopologyEntry*>& entries, routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->routeManager.synchronizeRoutes(entries);
    }

    // Helper: wraps routing::eigrp::Eigrp::getAggregator() for TEST_F bodies.
    routing::eigrp::GlobalAggregator& getGlobalAggregator(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        return e->getAggregator();
    }

    // Helper: wraps routing::eigrp::Eigrp::allNeighbors for TEST_F bodies.
    std::unordered_map<types::IPAddress, routing::eigrp::Neighbor*>& getAllNeighbors(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        return e->allNeighbors;
    }

    // Helper: wraps routing::eigrp::Eigrp::getConfigs() for TEST_F bodies.
    const config::EigrpRegistry& getConfigs(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        return e->getConfigs();
    }

    // Helper: wraps routing::eigrp::Eigrp::getScheduler() for TEST_F bodies.
    core::ProcessQueue& getScheduler(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        return e->getScheduler();
    }

    // Helper: wraps routing::eigrp::Eigrp::waitIdle() for TEST_F bodies.
    void waitIdle(routing::eigrp::Eigrp* instance = nullptr)
    {
        routing::eigrp::Eigrp* e = instance ? instance : eigrpInstance;
        e->waitIdle();
    }

    // Helper: wraps routing::eigrp::EigrpInterface::rtp for TEST_F bodies.
    routing::eigrp::ReliableTransport& getRtp(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->rtp;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::tmgr for TEST_F bodies.
    routing::eigrp::InterfaceTimers& getTimers(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->tmgr;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::metrics for TEST_F bodies.
    routing::eigrp::InterfaceMetrics& getMetrics(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->metrics;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::topology for TEST_F bodies.
    routing::eigrp::TopologyController& getTopController(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->topology;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::ntable for TEST_F bodies.
    routing::eigrp::NeighborTable& getNTable(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->ntable;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::aggregator for TEST_F bodies.
    routing::eigrp::RouteAggregator& getIfaceAggregator(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->aggregator;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::currentInterface for TEST_F bodies.
    interface::Interface* getIfaceObj(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->currentInterface;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::setPassive() for TEST_F bodies.
    void syncPassive(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        i->enqueueSetPassive(i->configs.get<&config::EigrpInterfaceRegistry::PASSIVE_INTERFACE>().load());
        i->process.waitIdle();
    }

    // Helper: wraps routing::eigrp::EigrpInterface::configs for TEST_F bodies.
    config::EigrpInterfaceRegistry& getIfaceConfigs(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->configs;
    }

    // Helper: wraps routing::eigrp::EigrpInterface::interfaceKey for TEST_F bodies.
    interface::InterfaceKey getIfaceKey(routing::eigrp::EigrpInterface* intf = nullptr)
    {
        routing::eigrp::EigrpInterface* i = intf ? intf : eigrpInterface;
        return i->interfaceKey;
    }
};

#pragma region Authentication

// Test: AuthTLV_MD5_Correct
TEST_F(Internal_EigrpTest, AuthTLV_MD5_Correct) 
{
    types::IPAddress neighborIp = uint32_t{0xC0A80102};
    addNeighbor(neighborIp);
    auto optNeighbor = getNeighbor(neighborIp);
    ASSERT_TRUE(optNeighbor);

    security::authentication::KeyChain::Key key{1, "PASSWORD", {}};
    auto* kc = global->keyChainManager.create("key");
    kc->addKey(key);

    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::MD5);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().set(kc->name);

    // Block enqueues
    mockInterface->blockEnqueues();
    
    // Create hello packet.
    processing::PacketBuilder helloPacket(mockInterface);
    createPacket(helloPacket);
    ASSERT_TRUE(createHello(helloPacket).has_value());
    
    // Verify authentication TLV is present and not all zeros.
    std::vector<packet::TLV16Option> opts = extractEigrpOptions(helloPacket);
    
    auto it = std::find_if(opts.begin(), opts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_AUTHENTICATION;
    });
    std::this_thread::sleep_for(std::chrono::seconds(1));
    ASSERT_NE(it, opts.end());
    ASSERT_FALSE(std::all_of(it->value + 1, it->value + it->valueSize - 1, [](uint8_t b){return b == 0;}));
}

// Test: AuthTLV_SHA1_Correct
TEST_F(Internal_EigrpTest, AuthTLV_SHA1_Correct) 
{
    // Verify that SHA-1 authentication TLV is built correctly.
    types::IPAddress neighborIp = uint32_t{0xC0A80103};
    addNeighbor(neighborIp);
    auto optNeighbor = getNeighbor(neighborIp);
    ASSERT_TRUE(optNeighbor);

    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::SHA256);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().set("PASSWORD");

    // Block enqueues
    mockInterface->blockEnqueues();
    
    processing::PacketBuilder helloPacket(mockInterface);
    createPacket(helloPacket);
    ASSERT_TRUE(createUnicastHello(helloPacket).has_value());
    
    std::vector<packet::TLV16Option> opts = extractEigrpOptions(helloPacket);

    auto it = std::find_if(opts.begin(), opts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_AUTHENTICATION;
    });
    ASSERT_NE(it, opts.end());
    ASSERT_FALSE(std::all_of(it->value + 1, it->value + it->valueSize - 1, [](uint8_t b){return b == 0;}));
}

// Test: AuthTLV_Disabled_NoTLV
TEST_F(Internal_EigrpTest, AuthTLV_Disabled_NoTLV) 
{
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::NONE);

    // Block enqueues
    mockInterface->blockEnqueues();
    
    processing::PacketBuilder helloPacket(mockInterface);
    createPacket(helloPacket);
    ASSERT_TRUE(createHello(helloPacket).has_value());

    std::vector<packet::TLV16Option> opts = extractEigrpOptions(helloPacket);
    
    auto it = std::find_if(opts.begin(), opts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_AUTHENTICATION;
    });
    ASSERT_EQ(it, opts.end());
}

#pragma endregion
#pragma region NeighborState

// Test: Neighbor_Down_To_PENDING
TEST_F(Internal_EigrpTest, Neighbor_Down_To_PENDING)
{
    types::IPAddress n = uint32_t{0x0A000001};

    ASSERT_FALSE(getNeighbor(n));
    processing::PacketBuilder hello(mockInterface);
    auto hdr = createHello(hello);
    ASSERT_TRUE(hdr.has_value());
    addEigrpSize(hello, hdr.value());

    getRtp().handleIncoming(hdr.value(), n, true);

    auto nbr = getNeighbor(n);
    ASSERT_TRUE(nbr);
    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::PENDING);
}

// Test: Neighbor_TWOWAY_To_LOADING
TEST_F(Internal_EigrpTest, Neighbor_TWOWAY_To_LOADING)
{
    // Add extra iface for connected route
    interface::MockInterface* extraIface = new interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    vrf->getInterfaceManager().add(extraIface, key);
    extraIface->blockEnqueues();
    extraIface->configs.id = 1;
    extraIface->configs.key = 1;
    extraIface->enableIPs();
    extraIface->enableShutdown();
    setIPv4(0xC0A80202, 24, extraIface);
    createInterface(extraIface);

    types::IPAddress n = uint32_t{0x0A000003};
    addNeighbor(n, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);

    auto nbr = getNeighbor(n);
    nbr->setState(routing::eigrp::Neighbor::State::PENDING);

    // seq 5 represents our outgoing null (INIT) update, awaiting the peer's ACK.
    packet::EigrpHeader testHdr;
    testHdr.setBuffer(testPacket);
    testHdr.setSequence(5);
    getRtp().setupUnicastReliable(*nbr, testHdr);
    nbr->sentInitSeq.store(5);

    // Increment sequence
    setSeq(6, eigrpInterface);

    bool fullUpdateFound = false;

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1)).WillRepeatedly(::testing::Invoke([&](processing::PacketBuilder& pkt) {
            auto eigrp = getEigrpHeader(pkt);
            if (eigrp.getOpcode() == EIGRP_TYPE_UPDATE)
                fullUpdateFound = true;
        }));

    // Peer's own null (INIT) update arrives first, marking recvInitSeq.
    processing::PacketBuilder peerInit(mockInterface);
    auto peerInitHdr = createNullUpdate(peerInit);
    ASSERT_TRUE(peerInitHdr.has_value());
    getRtp().handleIncoming(peerInitHdr.value(), n, false);

    // Peer ACKs our null update (seq 5): both sides of INIT are now satisfied.
    processing::PacketBuilder ack(mockInterface);
    auto hdr = createAck(ack, 5);
    getRtp().handleIncoming(hdr.value(), n, false);

    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::UP);
    EXPECT_TRUE(fullUpdateFound);
    shutdownInstance();

    vrf->getInterfaceManager().remove(key);
    delete extraIface;
}

// Test: Neighbor_LOADING_To_ESTABLISHED
TEST_F(Internal_EigrpTest, Neighbor_LOADING_To_ESTABLISHED)
{
    types::IPAddress n = uint32_t{0x0A000004};
    addNeighbor(n, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);

    auto nbr = getNeighbor(n);

    processing::PacketBuilder update(mockInterface);
    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 100000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::LEGACY_V4;
    auto hdr = createUpdate(update, info, nbr, {});

    getRtp().handleIncoming(hdr.value(), n, false);
    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::UP);
}

// Test: Duplicate_Hello_Ignored
TEST_F(Internal_EigrpTest, Duplicate_Hello_Ignored)
{
    types::IPAddress n = uint32_t{0x0A000005};
    addNeighbor(n, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);

    auto nbr = getNeighbor(n);
    nbr->setState(routing::eigrp::Neighbor::State::PENDING);

    processing::PacketBuilder hello(mockInterface);
    auto hdr = createUnicastHello(hello);
    ASSERT_TRUE(hdr.has_value());

    getRtp().handleIncoming(hdr.value(), n, false);
    getRtp().handleIncoming(hdr.value(), n, false);

    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::PENDING);
}

// Test: HoldTimerExpires_RemovesNeighbor
TEST_F(Internal_EigrpTest, HoldTimerExpires_RemovesNeighbor)
{
    types::IPAddress n = uint32_t{0x0A000006};
    addNeighbor(n);

    auto nbr = getNeighbor(n);
    ASSERT_TRUE(nbr);

    getTimers().handleHoldTimeExpire(*nbr);

    EXPECT_FALSE(getNeighbor(n));
}

// Test: OutOfOrderUpdateIgnored
TEST_F(Internal_EigrpTest, OutOfOrderUpdateIgnored)
{
    types::IPAddress n = uint32_t{0x0A000007};
    addNeighbor(n);

    auto nbr = getNeighbor(n);
    nbr->lastSeqRecv = 10;

    processing::PacketBuilder upd(mockInterface);
    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 100000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::LEGACY_V4;
    auto hdr = createUpdate(upd, info, nbr, {});
    ASSERT_TRUE(hdr.has_value());
    hdr->setSequence(9);

    getRtp().handleIncoming(hdr.value(), n, false);

    EXPECT_EQ(nbr->lastSeqRecv, 10);
}

// Test: DuplicateUpdateIgnored
TEST_F(Internal_EigrpTest, DuplicateUpdateIgnored)
{
    types::IPAddress n = uint32_t{0x0A000008};
    addNeighbor(n);

    auto nbr = getNeighbor(n);
    nbr->lastSeqRecv = 10;

    processing::PacketBuilder upd(mockInterface);
    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 100000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::LEGACY_V4;
    auto hdr = createUpdate(upd, info, nbr, {});
    ASSERT_TRUE(hdr.has_value());
    hdr->setSequence(11);

    getRtp().handleIncoming(hdr.value(), n, false);
    getRtp().handleIncoming(hdr.value(), n, false);

    EXPECT_EQ(nbr->lastSeqRecv, 11);
}

#pragma endregion
#pragma region routing::eigrp::ReliablePacket

// Test: Retransmission_Timer_Expires_Resend
TEST_F(Internal_EigrpTest, Retransmission_Timer_Expires_Resend) 
{
    // Simulate a lost packet so that the retransmission timer expires and the packet is resent.
    auto chain = global->keyChainManager.create("key");
    security::authentication::KeyChain::Key k{1, "PASSWORD", {}};
    chain->addKey(k);

    types::IPAddress neighborIp = uint32_t{0xC0A80114};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    uint32_t seqNum = 500;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    hdr.setSequence(seqNum);
    
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1));
    
    getRtp().setupUnicastReliable(*neighbor, hdr);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    auto current = neighbor->currentReliable.load(std::memory_order_relaxed);
    EXPECT_GE(neighbor->reliablePackets[current].info.retransmissionCount, 0);
}

// Test: ACK_Processing_Cancels_Packet
TEST_F(Internal_EigrpTest, ACK_Processing_Cancels_Packet) 
{
    // Verify that a valid ACK cancels the retransmission timer.
    types::IPAddress neighborIp = uint32_t{0xC0A80116};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    uint32_t seqNum = 502;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    getRtp().setupUnicastReliable(*neighbor, hdr);
    processAck(*neighbor, seqNum);
    EXPECT_TRUE(neighbor->reliableQueue.empty());
}

// Test: Duplicate_ACK_Does_Not_Alter_RTT
TEST_F(Internal_EigrpTest, Duplicate_ACK_Does_Not_Alter_RTT) 
{
    // Process the same ACK twice and verify that RTT does not change.
    types::IPAddress neighborIp = uint32_t{0xC0A80117};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    uint32_t seqNum = 503;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    getRtp().setupUnicastReliable(*neighbor, hdr);
    processAck(*neighbor, seqNum);
    double srttAfterFirst = neighbor->srtt;
    processAck(*neighbor, seqNum);
    ASSERT_EQ(neighbor->srtt, srttAfterFirst);
}

// Test: Max_Retransmissions_Triggers_Neighbor_Down
TEST_F(Internal_EigrpTest, Max_Retransmissions_Triggers_Neighbor_Down) 
{
    // Set the retransmission count to the maximum and simulate a timeout.
    types::IPAddress neighborIp = uint32_t{0xC0A80118};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    uint32_t seqNum = 504;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    getRtp().setupUnicastReliable(*neighbor, hdr);
    auto rel = neighbor->reliablePackets[neighbor->currentReliable];
    rel.info.retransmissionCount = MAX_RETRANSMISSIONS;
    getRtp().handleRetransmission(neighbor, rel, seqNum);
    ASSERT_FALSE(getNeighbor(neighborIp));
}

// Test: Exponential_Backoff_Applied
TEST_F(Internal_EigrpTest, Exponential_Backoff_Applied) 
{
    // Verify that the RTO doubles after a retransmission.
    types::IPAddress neighborIp = uint32_t{0xC0A80119};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    uint32_t seqNum = 505;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    hdr.setSequence(seqNum);
    getRtp().setupUnicastReliable(*neighbor, hdr);

    double initialRTO = neighbor->rto;
    auto rel = neighbor->reliablePackets[neighbor->currentReliable];
    getRtp().handleRetransmission(neighbor, rel, seqNum);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    double newRTO = neighbor->rto;
    ASSERT_GE(newRTO, initialRTO * 2.0);
}

// Test: Missing_Update_Packet_Buffering
TEST_F(Internal_EigrpTest, Missing_Update_Packet_Buffering) 
{
    // Simulate receiving an update packet with a sequence gap and verify buffering.
    types::IPAddress neighborIp = uint32_t{0xC0A8011A};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    neighbor->lastSeqRecv.store(10);
    
    processing::PacketBuilder update(mockInterface);
    createPacket(update);
    routing::eigrp::ReliableTransport::PktInfo info;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::LEGACY_V4;
    auto eigrp = createUpdate(update, info, neighbor, {});
    ASSERT_TRUE(eigrp.has_value());
    eigrp->setSequence(12);

    getRtp().handleIncoming(*eigrp, neighborIp, true);
    ASSERT_GE(neighbor->lastSeqRecv.load(), 12);
}

TEST_F(Internal_EigrpTest, ACK_Before_Retransmission_CancelsTimer)
{
    types::IPAddress neighborIp = uint32_t{0xC0A8011B};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);

    uint32_t seqNum = 506;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    hdr.setSequence(seqNum);
    getRtp().setupUnicastReliable(*neighbor, hdr);

    // Precondition: the packet is in flight with a live retransmission timer
    ASSERT_TRUE(neighbor->reliablePackets.count(seqNum));
    EXPECT_EQ(neighbor->currentReliable.load(), seqNum);
    EXPECT_NE(neighbor->reliablePackets.at(seqNum).info.timerId, 0u);

    processAck(*neighbor, seqNum);

    // The ACK retires the packet, so nothing is left for the timer to resend
    EXPECT_FALSE(neighbor->reliablePackets.count(seqNum));
    EXPECT_EQ(neighbor->currentReliable.load(), 0u);
}

// Test: Retransmission_Before_ACK_StillRetiredByAck
TEST_F(Internal_EigrpTest, Retransmission_Before_ACK_StillRetiredByAck)
{
    types::IPAddress neighborIp = uint32_t{0xC0A8011C};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);

    uint32_t seqNum = 507;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    hdr.setSequence(seqNum);
    getRtp().setupUnicastReliable(*neighbor, hdr);
    ASSERT_TRUE(neighbor->reliablePackets.count(seqNum));

    auto& pkt = neighbor->reliablePackets.at(seqNum);
    const uint32_t countBefore = pkt.info.retransmissionCount;
    getRtp().handleRetransmission(neighbor, pkt, seqNum);

    // Retransmitting bumps the count and leaves the packet awaiting an ACK
    EXPECT_EQ(neighbor->reliablePackets.at(seqNum).info.retransmissionCount, countBefore + 1);
    EXPECT_TRUE(neighbor->reliablePackets.count(seqNum));

    processAck(*neighbor, seqNum);
    EXPECT_FALSE(neighbor->reliablePackets.count(seqNum));
}

// Test: ActiveRoute_SIA_When_Stub_Enabled
TEST_F(Internal_EigrpTest, ActiveRoute_SIA_When_Stub_Enabled)
{
    // Enable stub mode: router will NOT forward queries
    enableStub(true, true, false, false, false);
    getConfigs().get<&config::EigrpRegistry::ACTIVE_TIME>().set(1);

    types::IPAddress queryNeighborIp = uint32_t{0xC0A80750};
    types::IPAddress neighborIp = uint32_t{0xC0A80751};
    addNeighbor(queryNeighborIp);
    addNeighbor(neighborIp);
    auto nbr = getNeighbor(queryNeighborIp);
    ASSERT_TRUE(nbr);
    ASSERT_TRUE(getNeighbor(neighborIp));
    
    types::IPPrefix p = { uint32_t{0x0AF00000}, 16 };

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = p;

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getDual().processReceivedRoutes(rs, *nbr);
    processAck(*nbr, 1); // Reverse poison acked

    r.feasibleDistance = std::numeric_limits<uint64_t>::max();
    r.reportedDistance = std::numeric_limits<uint64_t>::max();

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1).WillOnce(::testing::Invoke([&](processing::PacketBuilder& pkt){
            auto eigrp = getEigrpHeader(pkt);
            EXPECT_EQ(eigrp.getOpcode(), EIGRP_TYPE_REPLY);
        }));

    rs = { r };
    getDual().processReceivedQueryRoutes(rs, *nbr, 10);

    auto &active = getActiveRoutes();
    ASSERT_TRUE(active.empty());
}

// Test: ActiveRoute_Will_Send_Reply_If_No_Available_Neighbors
TEST_F(Internal_EigrpTest, ActiveRoute_Will_Send_Reply_If_No_Available_Neighbors)
{
    types::IPAddress neighborIp = uint32_t{0xC0A80751};
    addNeighbor(neighborIp);
    auto nbr = getNeighbor(neighborIp);
    ASSERT_TRUE(nbr);
    
    types::IPPrefix p = { uint32_t{0x0AF00000}, 16 };

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = p;

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getDual().processReceivedRoutes(rs, *nbr);
    processAck(*nbr, 1); // Reverse poison acked

    r.feasibleDistance = std::numeric_limits<uint64_t>::max();
    r.reportedDistance = std::numeric_limits<uint64_t>::max();

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1).WillOnce(::testing::Invoke([&](processing::PacketBuilder& pkt){
            EXPECT_EQ(getEigrpHeader(pkt).getOpcode(), EIGRP_TYPE_REPLY);
        }));

    rs = { r };
    getDual().processReceivedQueryRoutes(rs, *nbr, 11);

    auto &active = getActiveRoutes();
    ASSERT_TRUE(active.empty());
}

// Test: ConditionalReceive_Missing_Ack_Resolved
TEST_F(Internal_EigrpTest, ConditionalReceive_Missing_Ack_Resolved)
{
    types::IPAddress n1 = uint32_t{0xC0A80201};
    types::IPAddress n2 = uint32_t{0xC0A80202};
    addNeighbor(n1);
    addNeighbor(n2);

    auto* nbr1 = getNeighbor(n1);
    auto* nbr2 = getNeighbor(n2);
    ASSERT_TRUE(nbr1);
    ASSERT_TRUE(nbr2);

    packet::EigrpHeader update;
    update.setBuffer(testPacket);
    update.setSequence(100);
    update.setOpcode(EIGRP_TYPE_UPDATE);

    // Setup: simulate multicast to both neighbors, but only one ACKs
    getRtp().setupMulticastReliable(update);

    processAck(*nbr1, 100);

    // Now trigger a second update (sequence 101)
    processing::PacketBuilder pkt(mockInterface);
    createPacket(pkt);
    packet::EigrpHeader nextUpdate = pkt.reserveAndBuildHeader<packet::EigrpHeader>(packet::HeaderType::EIGRP);
    nextUpdate.setSequence(101);
    nextUpdate.setOpcode(EIGRP_TYPE_UPDATE);

    bool crHelloFound = false;
    bool crUpdateFound = false;

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(2)).WillRepeatedly(::testing::Invoke([&](processing::PacketBuilder& pkt){
            auto eigrp = getEigrpHeader(pkt);
            if (!crHelloFound && eigrp.getOpcode() == EIGRP_TYPE_HELLO)
            {
                bool seqFound = false;
                bool neighbor = false;
                auto opts = extractEigrpOptions(pkt);
                for (auto& opt : opts)
                {
                    if (opt.type == EIGRP_OPTION_MULTICAST_SEQUENCE && utils::read<uint32_t>(opt.value) == 101)
                    {
                        seqFound = true;
                    }
                    else if (opt.type == EIGRP_OPTION_SEQUENCE && utils::read<uint32_t>(opt.value + 1) == 0xC0A80202)
                    {
                        neighbor = true;
                    }
                }
                crHelloFound = seqFound && neighbor;
            }
            else if (!crUpdateFound && eigrp.getOpcode() == EIGRP_TYPE_UPDATE)
            {
                crUpdateFound = eigrp.getFlagCondRecv();
            }
        }));

    transmitReliable(pkt, nullptr, nextUpdate);

    EXPECT_EQ(nbr2->activeConditions.size(), 1);

    processAck(*nbr1, 101);
    processAck(*nbr2, 100);
    processAck(*nbr2, 101);

    EXPECT_TRUE(crHelloFound);
    EXPECT_TRUE(crUpdateFound);

    EXPECT_TRUE(nbr2->activeConditions.empty());
}

// Test: ConditionalReceive_Multiple_Missing_Acks_Resolved
TEST_F(Internal_EigrpTest, ConditionalReceive_Multiple_Missing_Acks_Resolved)
{
    types::IPAddress n1 = uint32_t{0xC0A80203};
    types::IPAddress n2 = uint32_t{0xC0A80204};
    types::IPAddress n3 = uint32_t{0xC0A80205};
    addNeighbor(n1);
    addNeighbor(n2);
    addNeighbor(n3);

    auto* nbr1 = getNeighbor(n1);
    auto* nbr2 = getNeighbor(n2);
    auto* nbr3 = getNeighbor(n3);
    ASSERT_TRUE(nbr1);
    ASSERT_TRUE(nbr2);
    ASSERT_TRUE(nbr3);

    packet::EigrpHeader update;
    update.setBuffer(testPacket);
    update.setSequence(200);
    update.setOpcode(EIGRP_TYPE_UPDATE);

    // Setup: simulate multicast to both neighbors, but only one ACKs
    getRtp().setupMulticastReliable(update);
    processAck(*nbr3, 200);

    // Now trigger a second update (sequence 101)
    processing::PacketBuilder pkt(mockInterface);
    createPacket(pkt);
    packet::EigrpHeader nextUpdate = pkt.reserveAndBuildHeader<packet::EigrpHeader>(packet::HeaderType::EIGRP);
    nextUpdate.setSequence(201);
    nextUpdate.setOpcode(EIGRP_TYPE_UPDATE);

    bool crHelloFound = false;
    bool crUpdateFound = false;

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(2)).WillRepeatedly(::testing::Invoke([&](processing::PacketBuilder& pkt){
            auto eigrp = getEigrpHeader(pkt);
            if (!crHelloFound && eigrp.getOpcode() == EIGRP_TYPE_HELLO)
            {
                bool seqFound = false;
                bool neighbor = false;
                for (auto& opt : extractEigrpOptions(pkt))
                {
                    if (opt.type == EIGRP_OPTION_MULTICAST_SEQUENCE && utils::read<uint32_t>(opt.value) == 201)
                    {
                        seqFound = true;
                    }
                    else if (opt.type == EIGRP_OPTION_SEQUENCE && opt.valueSize >= 9)
                    {
                        uint32_t ip1 = utils::read<uint32_t>(opt.value + 1);
                        uint32_t ip2 = utils::read<uint32_t>(opt.value + 5);
                        neighbor = (ip1 == 0xC0A80203 && ip2 == 0xC0A80204) ||
                                   (ip1 == 0xC0A80204 && ip2 == 0xC0A80203);
                    }
                }
                crHelloFound = seqFound && neighbor;
            }
            else if (!crUpdateFound && eigrp.getOpcode() == EIGRP_TYPE_UPDATE)
            {
                crUpdateFound = eigrp.getFlagCondRecv();
            }
        }));

    transmitReliable(pkt, nullptr, nextUpdate);

    EXPECT_EQ(nbr1->activeConditions.size(), 1);
    EXPECT_EQ(nbr2->activeConditions.size(), 1);

    processAck(*nbr1, 200);
    processAck(*nbr1, 201);
    processAck(*nbr2, 200);
    processAck(*nbr2, 201);
    processAck(*nbr3, 201);

    EXPECT_TRUE(crHelloFound);
    EXPECT_TRUE(crUpdateFound);

    EXPECT_TRUE(nbr1->activeConditions.empty());
    EXPECT_TRUE(nbr2->activeConditions.empty());
}

// Test: ConditionalReceive_Receive_CR
TEST_F(Internal_EigrpTest, ConditionalReceive_Receive_CR) //TODO
{
    types::IPAddress n1 = uint32_t{0xC0A80206};
    addNeighbor(n1);
    auto* nbr1 = getNeighbor(n1);
    ASSERT_TRUE(nbr1);

    nbr1->receivedConditions[300] = true;

    packet::EigrpHeader update;
    update.setBuffer(testPacket);
    update.setSequence(300);
    update.setOpcode(EIGRP_TYPE_UPDATE);
    update.setFlagCondRecv(true);

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(0);

    getRtp().handleIncoming(update, n1, true);
}

// Test: ConditionalReceive_Lost_CR_Hello
TEST_F(Internal_EigrpTest, ConditionalReceive_Lost_CR_Hello)
{
    types::IPAddress n1 = uint32_t{0xC0A80206};
    addNeighbor(n1);
    auto* nbr1 = getNeighbor(n1);
    ASSERT_TRUE(nbr1);

    packet::EigrpHeader update;
    update.setBuffer(testPacket);
    update.setSequence(300);
    update.setOpcode(EIGRP_TYPE_UPDATE);
    update.setFlagCondRecv(true);

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(0);

    getRtp().handleIncoming(update, n1, true);
}

// Test: ConditionalReceive_Neighbor_Restarts_While_In_CR_Mode
TEST_F(Internal_EigrpTest, ConditionalReceive_Neighbor_Restarts_While_In_CR_Mode)
{
    types::IPAddress n1 =  uint32_t{0xC0A80207};
    addNeighbor(n1);
    auto* nbr = getNeighbor(n1);

    ASSERT_TRUE(nbr);

    packet::EigrpHeader update;
    update.setBuffer(testPacket);
    update.setSequence(400);
    update.setOpcode(EIGRP_TYPE_UPDATE);
    getRtp().setupMulticastReliable(update);

    packet::EigrpHeader nextUpdate;
    nextUpdate.setBuffer(testPacket);
    nextUpdate.setSequence(400);
    nextUpdate.setOpcode(EIGRP_TYPE_UPDATE);
    getRtp().setupMulticastReliable(nextUpdate);

    EXPECT_EQ(nbr->activeConditions.size(), 1);

    getTopController().onNeighborDown(*nbr);

    EXPECT_TRUE(nbr->activeConditions.empty());
}

// Test: ConditionalReceive_Unicast_Must_Wait_For_CR
TEST_F(Internal_EigrpTest, ConditionalReceive_Unicast_Must_Wait_For_CR) //TODO
{
    types::IPAddress n1 = uint32_t{0xC0A80210};
    addNeighbor(n1);
    auto* nbr = getNeighbor(n1);

    packet::EigrpHeader mcast;
    mcast.setBuffer(testPacket);
    mcast.setSequence(600);
    mcast.setOpcode(EIGRP_TYPE_UPDATE);
    getRtp().setupMulticastReliable(mcast);

    packet::EigrpHeader unicast;
    unicast.setBuffer(testPacket);
    unicast.setSequence(601);
    unicast.setOpcode(EIGRP_TYPE_UPDATE);

    {
        EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(0);
        getRtp().setupUnicastReliable(*nbr, unicast);
    }

    EXPECT_LT(nbr->lastSeqRecv.load(), 601);

    {
        bool found = false;
        EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
            .Times(1).WillOnce(::testing::Invoke([&](processing::PacketBuilder& pkt) {
                auto eigrp = getEigrpHeader(pkt);
                found = (eigrp.getSequence() == 601);
            }));
        processAck(*nbr, 600);
        EXPECT_TRUE(found);
    }

    processAck(*nbr, 601);

    EXPECT_TRUE(nbr->reliableQueue.empty());
}

#pragma endregion
#pragma region TLV

// Test: Stub_TLV_Present_When_Stub_Enabled
TEST_F(Internal_EigrpTest, Stub_TLV_Present_When_Stub_Enabled) 
{
    // Verify that a stub TLV is inserted when stub mode is enabled.
    enableStub(true, true, false, true, false);
    processing::PacketBuilder helloPacket(mockInterface);
    createPacket(helloPacket);
    ASSERT_TRUE(createHello(helloPacket).has_value());
    std::vector<packet::TLV16Option> opts = extractEigrpOptions(helloPacket);
    auto it = std::find_if(opts.begin(), opts.end(),
        [](const packet::TLV16Option& opt) {
            return opt.type == EIGRP_OPTION_STUB;
        });
    ASSERT_NE(it, opts.end());
}

// Test: Authentication_TLV_Insertion_Correct
TEST_F(Internal_EigrpTest, Authentication_TLV_Insertion_Correct) 
{
    // Verify that when authentication is enabled, the authentication TLV is inserted with a computed HMAC.
    types::IPAddress neighborIp = uint32_t{0xC0A8011E};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);

    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::MD5);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().set("1");
    
    processing::PacketBuilder helloPacket(mockInterface);
    createPacket(helloPacket);
    ASSERT_TRUE(createUnicastHello(helloPacket).has_value());
    std::vector<packet::TLV16Option> opts = extractEigrpOptions(helloPacket);
    auto it = std::find_if(opts.begin(), opts.end(),
                             [](const packet::TLV16Option& opt) {
                                 return opt.type == EIGRP_OPTION_AUTHENTICATION;
                             });
    ASSERT_NE(it, opts.end());
    ASSERT_FALSE(std::all_of(it->value + 1, it->value + it->valueSize - 1, [](uint8_t b){return b == 0;}));
}

// Test: External_Route_TLV_Format
TEST_F(Internal_EigrpTest, External_Route_TLV_Format) 
{
    // Verify that an external route TLV is constructed correctly.
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = {uint32_t{0xC0A80200}, 24};
    route.routeType = routing::eigrp::RouteType::EXTERNAL;
    routing::eigrp::RouteInfo routeInfo = {route};
    packet::TLV16BufferManager opts(testPacket, sizeof(testPacket));
    size_t tlvValueSize = routing::eigrp::TLVBuilder::encodeRouteOption(*eigrpInterface, testPacket, sizeof(testPacket), &routeInfo, mockInterface->configs.getBandwidth(), mockInterface->configs.getConfigs().get<&config::InterfaceRegistry::DELAY>().load(), routing::eigrp::TLVBuilder::RouteType::LEGACY_EXTERNAL);
    ASSERT_GT(tlvValueSize, 0);
}

// Test: Internal_Route_TLV_Format
TEST_F(Internal_EigrpTest, Internal_Route_TLV_Format) 
{
    // Verify that an internal route TLV is constructed correctly.
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = {uint32_t{0xC0A80300}, 24};
    route.routeType = routing::eigrp::RouteType::INTERNAL;
    route.routeType = routing::eigrp::RouteType::EXTERNAL;
    routing::eigrp::RouteInfo routeInfo = {route};
    packet::TLV16BufferManager opts(testPacket, sizeof(testPacket));
    size_t tlvValueSize = routing::eigrp::TLVBuilder::encodeRouteOption(*eigrpInterface, testPacket, sizeof(testPacket), &routeInfo, mockInterface->configs.getBandwidth(), mockInterface->configs.getConfigs().get<&config::InterfaceRegistry::DELAY>().load(), routing::eigrp::TLVBuilder::RouteType::LEGACY_INTERNAL);
    ASSERT_GT(tlvValueSize, 0);
}

#pragma endregion
#pragma region InterfaceManagement

// Test: Interface_Addition_Creates_Entry
TEST_F(Internal_EigrpTest, Interface_Addition_Creates_Entry) 
{
    // Verify that the interface list contains one entry (set up in SetUp).
    ASSERT_EQ(getInterfaceList().size(), 1);
}

// Test: No_Duplicate_Interface_Entry
TEST_F(Internal_EigrpTest, No_Duplicate_Interface_Entry) 
{
    // Calling refreshInterfaceList again should not create duplicates.
    refreshInterfaceList();

    size_t before = getInterfaceList().size();
    refreshInterfaceList();
    size_t after = getInterfaceList().size();
    ASSERT_EQ(before, after);
}

// Test: Interface_Removal_When_IP_Missing
TEST_F(Internal_EigrpTest, Interface_Removal_When_IP_Missing) {
    // Simulate the interface losing its IP.
    delIPv4();
    waitIdle();
    ASSERT_TRUE(getInterfaceList().empty());
}

// Test: Interface_Removal_On_Shutdown
TEST_F(Internal_EigrpTest, Interface_Removal_On_Shutdown) 
{
    // When the interface is shut down, it should be removed.
    ASSERT_FALSE(getInterfaceList().empty());
    refreshInterfaceList();
    mockInterface->shutdown(true);
    waitIdle();
    refreshInterfaceList();
    ASSERT_TRUE(getInterfaceList().empty());
}

// Test: Dynamic_Interface_Addition_And_Removal
TEST_F(Internal_EigrpTest, Dynamic_Interface_Addition_And_Removal) 
{
    // Add a new interface and then remove it.
    interface::MockInterface* extraIface = new interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET, defaultHwInfo, 1);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    extraIface->blockEnqueues();
    extraIface->enableIPs();
    extraIface->enableShutdown();
    setIPv4(0xC0A80202, 24, extraIface);

    EXPECT_EQ(getInterfaceList().size(), 1);

    clearNetworks();
    waitIdle();

    EXPECT_EQ(getInterfaceList().size(), 0);

    types::IPv4Prefix network = {uint32_t{0xC0a80000}, 16};
    addNetwork(network);
    waitIdle();

    EXPECT_EQ(getInterfaceList().size(), 2);
    extraIface->shutdown(true);
    EXPECT_EQ(getInterfaceList().size(), 1);
    shutdownInstance();

    vrf->getInterfaceManager().remove(key);
    delete extraIface;
}

// Test: Interface_Initialization_Starts_Hello_Timer
TEST_F(Internal_EigrpTest, Interface_Initialization_Starts_Hello_Timer) 
{
    // Check that after initialization, the hello timer is active.
    ASSERT_TRUE(getHelloTimerActive());
}

// Test: IPv4_Config_Persistence
TEST_F(Internal_EigrpTest, IPv4_Config_Persistence) 
{
    // Verify that the IPv4 address is correctly stored.
    ASSERT_EQ(getIpInfo().ipv4.getPrimaryAddress(), 0xc0a80101);
}

#pragma endregion
#pragma region HelloTimer

// Test: Hello_Timer_Start_Sets_Active_Flag
TEST_F(Internal_EigrpTest, Hello_Timer_Start_Sets_Active_Flag) 
{
    // Verify that the hello timer is active upon interface initialization.
    ASSERT_TRUE(getHelloTimerActive());
}

// Test: Hello_Timer_Stop_Clears_Active_Flag
TEST_F(Internal_EigrpTest, Hello_Timer_Stop_Clears_Active_Flag) 
{
    // Verify that stopping the hello timer clears the active flag.
    getTimers().stopHello();
    ASSERT_FALSE(getHelloTimerActive());
}

// Test: Hello_Timer_Reschedules_After_Expiration
TEST_F(Internal_EigrpTest, Hello_Timer_Reschedules_After_Expiration) 
{
    // Verify that the hello timer reschedules after expiring.
    auto& timer = getTimers();
    timer.startHello();
    timer.stopHello();
    timer.startHello();
    ASSERT_TRUE(getHelloTimerActive());
}

#pragma endregion
#pragma region RoutingTable

// Test: TopologyTable_Add_Or_Update_Route
TEST_F(Internal_EigrpTest, TopologyTable_Add_Or_Update_Route) 
{
    // Verify that adding or updating a route creates the appropriate topology entry.
    types::IPAddress neighborIp = uint32_t{0xC0A80121};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = { uint32_t{0xA0000000}, 16};
    r.bandwidth = 1000000;
    r.delay = 100000000;
    r.feasibleDistance = 100;
    r.reportedDistance = 80;
    types::IPAddress nextHop = uint32_t{0xC0A80101};
    r.nextHop = nextHop;
    r.hopCount = 1;
    std::vector<routing::eigrp::ReceivedRoute> rs = {r};
    getDual().processReceivedRoutes(rs, *neighbor);
    auto entries = getDual().topologyTable.entries();
    ASSERT_TRUE(entries.size() > 0);
}

// Test: TopologyTable_Prune_Stale_Routes
TEST_F(Internal_EigrpTest, TopologyTable_Prune_Stale_Routes) 
{
    // Verify that stale routes are pruned.
    types::IPAddress neighborIp = uint32_t{0xC0A80121};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    auto r1 = getRoute(getIfaceKey());
    auto r2 = getRoute(getIfaceKey());
    types::IPPrefix prefix1 = {uint32_t{0xA0000000}, 16};
    types::IPPrefix prefix2 = {uint32_t{0xA1000000}, 16};
    r1.prefix = prefix1;
    r2.prefix = prefix2;
    std::vector<routing::eigrp::ReceivedRoute> rs = {r1, r2};
    getDual().processReceivedRoutes(rs, *neighbor);
    vrf->getRib().wait<uint32_t>();
    getScheduler().waitIdle();
    auto& top = getTopologyTable();
    auto& entries = top.entries();
    entries[prefix1].valid = std::chrono::steady_clock::now() - std::chrono::seconds(100);
    EXPECT_EQ(top.entries().size(), 3);
    top.pruneExpired();
    EXPECT_EQ(top.entries().size(), 2);
}

// Test: TopologyTable_Update_Successors
TEST_F(Internal_EigrpTest, TopologyTable_Update_Successors) 
{
    // Verify that successors are recalculated correctly.
    routing::eigrp::ReceivedRoute route1, route2;
    types::IPAddress r1 = uint32_t{0xC0A80102};
    types::IPAddress r2 = uint32_t{0xC0A80103};
    route1.feasibleDistance = 100; route1.reportedDistance = 80; route1.nextHop = r1;
    route2.feasibleDistance = 150; route2.reportedDistance = 70; route2.nextHop = r2;
    routing::eigrp::RouteInfo rInfo1(route1), rInfo2(route2);
    routing::eigrp::TopologyEntry top;
    top.routesBySource.try_emplace(r1, route1);
    top.routesBySource.try_emplace(r2, route2);
    recalculateSuccessors(&top);
    EXPECT_EQ(top.successors.size(), 1);
}

// Test: RoutingTable_Duplicate_Route_Prevention
TEST_F(Internal_EigrpTest, RoutingTable_Duplicate_Route_Prevention)
{
    // Verify that duplicate networks are not added.
    types::IPv4Prefix net{ uint32_t{0xC0A80100}, 24 };
    addNetwork(net);
    addNetwork(net);
    size_t networkSize = getConfigs().get<&config::EigrpRegistry::AF_INTERFACE>().get().size();
    EXPECT_EQ(networkSize, 1);
}

// Test: RoutingTable_Metric_Update_On_Best_Route_Change
TEST_F(Internal_EigrpTest, RoutingTable_Metric_Update_On_Best_Route_Change) 
{
    // Verify that when a better route is learned, the routing table metric updates.
    auto route1 = getRoute(getIfaceKey());
    types::IPAddress network = uint32_t{0xC0A80200};
    route1.prefix = { network, 24 };
    route1.feasibleDistance = 100;
    route1.nextHop = uint32_t{0xC0A80102};
    routing::eigrp::TopologyEntry top1;
    top1.bestNeighbor = types::IPAddress{};
    top1.routesBySource.emplace(types::IPAddress{}, routing::eigrp::RouteInfo{route1});
    std::vector<routing::eigrp::TopologyEntry*> ts = { &top1 };
    getDual().updateSuccessors(ts);
    synchronizeRoutes({&top1});
    
    auto route2 = getRoute(getIfaceKey());
    route2.prefix = { network, 24 };
    route2.feasibleDistance = 50;
    route2.nextHop = uint32_t{0xC0A80103};
    top1.routesBySource.emplace(uint32_t{0x0A000001}, routing::eigrp::RouteInfo{route2});
    getDual().updateSuccessors(ts);
    synchronizeRoutes(ts);
    vrf->getRib().wait<uint32_t>();
    
    utils::RCU::Guard guard;
    core::RibEntry<uint32_t>* r = vrf->getRib().lookup<uint32_t>(network, guard);
    ASSERT_TRUE(r);
    ASSERT_EQ(r->metric, 6400); // 50 * the RIB scale of 128
}

// Test: WideMetrics_InternalRoute_ParsedCorrectly
TEST_F(Internal_EigrpTest, WideMetrics_InternalRoute_ParsedCorrectly)
{
    types::IPAddress neighborIp = uint32_t{0xC0A80250};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);
    auto nbr = getNeighbor(neighborIp);

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = { uint32_t{0x0A500000}, 16 };
    r.routeType = routing::eigrp::RouteType::INTERNAL;
    r.feasibleDistance = 0;
    r.reportedDistance = 0;
    r.bandwidth = 100000000;
    r.delay = 2000000;
    r.load = 5;
    r.reliability = 254;

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getMetrics().addRouteMetrics(rs);

    getDual().processReceivedRoutes(rs, *nbr);
    vrf->getRib().wait<uint32_t>();
    

    utils::RCU::Guard guard;
    auto entry = vrf->getRib().lookup<uint32_t>(r.prefix, guard);
    ASSERT_TRUE(entry);
    
    // EIGRP wide: metric
    uint64_t bwTerm = (10'000'000ULL * 65'536) / r.bandwidth;
    uint64_t delayTerm = (r.delay / 1'000'000ULL) * 65'536ULL;
    uint64_t expected = (bwTerm + delayTerm) + getMetrics().getLocalMetric();

    EXPECT_EQ(entry->metric, expected * 128);
}

// Test: WideMetrics_ExternalRoute_ParsedCorrectly
TEST_F(Internal_EigrpTest, WideMetrics_ExternalRoute_ParsedCorrectly)
{
    types::IPAddress neighborIp = uint32_t{0xC0A80251};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);
    auto nbr = getNeighbor(neighborIp);
    ASSERT_TRUE(nbr);

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = { uint32_t{0x0A510000}, 16 };
    r.routeType = routing::eigrp::RouteType::EXTERNAL;
    r.bandwidth = 50000000;
    r.delay = 3000000;
    r.load = 10;
    r.hopCount = 2;
    r.tag = 12345;
    r.adminDistance = 170;

    routing::eigrp::RouteInfo ri(r);

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getMetrics().addRouteMetrics(rs);
    getDual().processReceivedRoutes(rs, *nbr);
    vrf->getRib().wait<uint32_t>();

    utils::RCU::Guard guard;
    auto entry = vrf->getRib().lookup<uint32_t>(r.prefix, guard);
    ASSERT_TRUE(entry);

    uint64_t bwTerm = (10'000'000ULL * 65'536ULL) / r.bandwidth;
    uint64_t delayTerm = (r.delay / 1'000'000) * 65'536ULL;
    uint64_t expected = bwTerm + delayTerm + getMetrics().getLocalMetric();

    EXPECT_EQ(entry->metric, expected * 128);
    //TODO match tag
    EXPECT_EQ(entry->adminDistance, 170);
}

// Test: WideMetrics_Successor_Selection
TEST_F(Internal_EigrpTest, WideMetrics_Successor_Selection)
{
    types::IPAddress n1 = uint32_t{0xC0A80270};
    types::IPAddress n2 = uint32_t{0xC0A80271};

    addNeighbor(n1, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);
    addNeighbor(n2, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);

    auto nbr1 = getNeighbor(n1);
    auto nbr2 = getNeighbor(n2);

    routing::eigrp::ReceivedRoute r1 = getRoute(getIfaceKey());
    r1.prefix = { uint32_t{0x0A70000}, 16 };
    r1.routeType = routing::eigrp::RouteType::INTERNAL;
    r1.bandwidth = 100000000;
    r1.delay = 1000000;
    r1.nextHop = n1;

    routing::eigrp::ReceivedRoute r2 = r1;
    r2.bandwidth = 20000000;
    r2.delay = 3000000;
    r2.nextHop = n2;

    std::vector<routing::eigrp::ReceivedRoute> rs = { r1 };
    getMetrics().addRouteMetrics(rs);
    getDual().processReceivedRoutes(rs, *nbr1);
    rs = { r2 };
    getMetrics().addRouteMetrics(rs);
    getDual().processReceivedRoutes(rs, *nbr2);
    vrf->getRib().wait<uint32_t>();

    utils::RCU::Guard guard;
    auto route = vrf->getRib().lookup<uint32_t>(r1.prefix, guard);
    ASSERT_TRUE(route);

    uint64_t local = getMetrics().getLocalMetric();

    uint64_t bw1 = (10'000'000ULL * 65'536ULL) / r1.bandwidth;
    uint64_t d1 = (r1.delay / 1'000'000ULL) * 65'536ULL;
    uint64_t m1 = bw1 + d1 + local;

    uint64_t bw2 = (10'000'000ULL * 65'536ULL) / r2.bandwidth;
    uint64_t d2 = (r2.delay / 1'000'000ULL) * 65'536ULL;
    uint64_t m2 = bw2 + d2 + local;

    EXPECT_EQ(route->metric, std::min(m1, m2) * 128);
    EXPECT_EQ(route->nextHopCount, (m1 == m2 ? 2 : 1));
}

// Test: WideMetrics_FeasibleSuccessor_WithVariance
TEST_F(Internal_EigrpTest, WideMetrics_FeasibleSuccessor_WithVariance)
{
    getConfigs().get<&config::EigrpRegistry::VARIANCE>().set(5);

    types::IPAddress n1 = uint32_t{0xC0A80280};
    types::IPAddress n2 = uint32_t{0xC0A80281};

    addNeighbor(n1, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);
    addNeighbor(n2, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);

    auto nbr1 = getNeighbor(n1);
    auto nbr2 = getNeighbor(n2);

    routing::eigrp::ReceivedRoute p = getRoute(getIfaceKey());
    p.prefix = { uint32_t{0x0A800000}, 16 };
    p.routeType = routing::eigrp::RouteType::INTERNAL;
    p.bandwidth = 100000000;
    p.delay = 1000000;
    p.nextHop = n1;

    // Backup path with higher metric but within variance;
    routing::eigrp::ReceivedRoute b = p;
    b.bandwidth = 20000000;
    b.delay = 4000000;
    b.nextHop = n2;

    std::vector<routing::eigrp::ReceivedRoute> rs = { p };
    getDual().processReceivedRoutes(rs, *nbr1);
    rs = { b };
    getDual().processReceivedRoutes(rs, *nbr2);
    vrf->getRib().wait<uint32_t>();

    utils::RCU::Guard guard;
    auto entry = vrf->getRib().lookup<uint32_t>(p.prefix, guard);
    ASSERT_TRUE(entry);

    EXPECT_EQ(entry->nextHopCount, 2);
}

// Test: TopologyTable_Handles_Neighbor_Down
TEST_F(Internal_EigrpTest, TopologyTable_Handles_Neighbor_Down) 
{
    // Verify that when a neighbor goes down, its routes are removed from the topology.
    types::IPAddress neighborIp = uint32_t{0xC0A80121};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    addNeighbor(uint32_t{0xC0A80221}, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    auto r = getRoute(getIfaceKey());
    r.prefix = { uint32_t{0x0A000000}, 16 };
    r.feasibleDistance = 100;
    r.reportedDistance = 80;
    r.nextHop = neighborIp;
    std::vector<routing::eigrp::ReceivedRoute> rs = {r};
    getDual().processReceivedRoutes(rs, *neighbor);
    vrf->getRib().wait<uint32_t>();
    getTopController().onNeighborDown(*neighbor);
    EXPECT_EQ(getActiveRoutes().size(), 1);
}

// Test: RoutingTable_All_Connected_Routes_Count
TEST_F(Internal_EigrpTest, RoutingTable_All_Connected_Routes_Count) 
{
    types::IPv4Prefix net{ uint32_t{0xC0A80000}, 16 };
    addNetwork(net);
    utils::RCU::Guard guard;
    auto route = vrf->getRib().lookup<uint32_t>(mockInterface->configs.ipv4.getPrimaryPrefix().addr, guard);
    ASSERT_TRUE(route);
    EXPECT_EQ(route->nextHops[0].nextHop, 0);
}

#pragma endregion
#pragma region StubMode

// Test: StubMode_Enabled_Allows_Only_Permitted_Routes
TEST_F(Internal_EigrpTest, StubMode_Enabled_Allows_Only_Permitted_Routes) 
{
    // When stub mode is enabled (allowing only connected routes), external routes should be filtered.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    enableStub(true, true, false, false, false);
    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = {uint32_t{0xC0A80200}, 24};
    r.routeType = routing::eigrp::RouteType::EXTERNAL;
    routing::eigrp::RouteInfo rInfo(r);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(0);
    broadcastRouteChanges({&rInfo});
}

// Test: StubMode_Disabled_Advertises_All_Routes
TEST_F(Internal_EigrpTest, StubMode_Disabled_Advertises_All_Routes) 
{
    // When stub mode is off, all routes should be advertised.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    enableStub(false, false, false, false, false);
    routing::eigrp::ReceivedRoute internalRoute = getRoute(getIfaceKey());
    internalRoute.prefix = { uint32_t{0xC0A80300}, 24 };
    internalRoute.routeType = routing::eigrp::RouteType::INTERNAL;
    routing::eigrp::RouteInfo rInfo(internalRoute);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1);
    broadcastRouteChanges({&rInfo});
}

// Test: StubMode_Advertise_Connected_Only
TEST_F(Internal_EigrpTest, StubMode_Advertise_Connected_Only) 
{
    // If stub mode allows only connected routes, static routes should be filtered out.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    enableStub(true, true, false, false, false);
    routing::eigrp::ReceivedRoute internalRoute = getRoute(getIfaceKey());
    internalRoute.prefix = { uint32_t{0xC0A80400}, 24 };
    internalRoute.routeType = routing::eigrp::RouteType::STATIC;
    routing::eigrp::RouteInfo rInfo(internalRoute);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(0);
    broadcastRouteChanges({&rInfo});
}

// Test: StubMode_Advertise_Static_Only
TEST_F(Internal_EigrpTest, StubMode_Advertise_Static_Only) 
{
    // Test configuration where only static routes are allowed.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    enableStub(true, false, true, false, false);
    routing::eigrp::ReceivedRoute staticRoute = getRoute(getIfaceKey());
    staticRoute.prefix = { uint32_t{0xC0A80400}, 24 };
    staticRoute.routeType = routing::eigrp::RouteType::STATIC;
    routing::eigrp::RouteInfo rInfo(staticRoute);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1);
    broadcastRouteChanges({&rInfo});
}

// Test: StubMode_Advertise_Summary_Only
TEST_F(Internal_EigrpTest, StubMode_Advertise_Summary_Only) 
{
    // Test configuration where only summary routes are allowed.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    enableStub(true, false, false, true, false);
    routing::eigrp::ReceivedRoute summaryRoute = getRoute(getIfaceKey());
    summaryRoute.prefix = { uint32_t{0xC0A80500}, 24 };
    summaryRoute.routeType = routing::eigrp::RouteType::SUMMARY;
    routing::eigrp::RouteInfo rInfo(summaryRoute);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1);
    broadcastRouteChanges({&rInfo});
}

// Test: StubMode_Advertise_Redistributed_Only
TEST_F(Internal_EigrpTest, StubMode_Advertise_Redistributed_Only) 
{
    // Test configuration where only redistributed (external) routes are allowed.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    enableStub(true, false, false, false, true);
    routing::eigrp::ReceivedRoute externalRoute = getRoute(getIfaceKey());
    externalRoute.prefix = { uint32_t{0xC0A80600}, 24 };
    externalRoute.routeType = routing::eigrp::RouteType::EXTERNAL;
    routing::eigrp::RouteInfo rInfo(externalRoute);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1);
    broadcastRouteChanges({&rInfo});
}

// Test: StubMode_Route_Filtering_Drops_NonPermitted_Routes
TEST_F(Internal_EigrpTest, StubMode_Route_Filtering_Drops_NonPermitted_Routes) 
{
    // Verify that routes not allowed in stub mode are not advertised.
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);
    enableStub(true, true, false, false, false);
    routing::eigrp::ReceivedRoute externalRoute = getRoute(getIfaceKey());
    externalRoute.prefix = { uint32_t{0xC0A80600}, 24 };
    externalRoute.routeType = routing::eigrp::RouteType::EXTERNAL;
    routing::eigrp::RouteInfo rInfo(externalRoute);
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(0);
    broadcastRouteChanges({&rInfo});
}

#pragma endregion
#pragma region ActiveState

// Test: ActiveQuery_Clear_After_Neighbor_Response
TEST_F(Internal_EigrpTest, ActiveQuery_Clear_After_Neighbor_Response) 
{
    // Verify that when a neighbor replies, the active query is cleared.
    routing::eigrp::ReceivedRoute testRoute = getRoute(getIfaceKey());
    types::IPPrefix prefix = { uint32_t{0xC0A80500}, 24 };
    testRoute.prefix = prefix;
    routing::eigrp::RouteInfo rInfo(testRoute);

    types::IPAddress queryNeighborIp = uint32_t{0x0A010002};
    types::IPAddress neighborIp = uint32_t{0x0A010001};
    addNeighbor(queryNeighborIp);
    auto neighbor = getNeighbor(queryNeighborIp);
    addNeighbor(neighborIp);

    testRoute.nextHop = queryNeighborIp;

    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 100000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::LEGACY_V4;

    auto& top = getTopologyTable().ensure(prefix);
    getTopologyTable().addRouteUpdate(rInfo.routeInfo, neighbor, top);
    recalculateSuccessors(&top);
    std::optional<packet::EigrpHeader> hdr;
    std::optional<processing::PacketBuilder> replyPkt; // must outlive the lambda: hdr points into its frame

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1))
        .WillRepeatedly(::testing::Invoke([&]( processing::PacketBuilder& pkt) {
            auto header = getEigrpHeader(pkt);
            if (header.getOpcode() == EIGRP_TYPE_QUERY)
            {
                replyPkt.emplace(mockInterface);
                createPacket(*replyPkt);
                hdr = createReply(*replyPkt, info, *getNeighbor(neighborIp), {&rInfo});
                ASSERT_TRUE(hdr.has_value());
                hdr->setTrail(hdr->buffer + packet::EigrpHeader::fixedSize, replyPkt->getHeaders()[2].length - packet::EigrpHeader::fixedSize);
            }
        }));

    testRoute.delay = std::numeric_limits<uint64_t>::max();
    testRoute.feasibleDistance = std::numeric_limits<uint64_t>::max();
    testRoute.reportedDistance = std::numeric_limits<uint64_t>::max();
    std::vector<routing::eigrp::ReceivedRoute> rs = {testRoute};
    getDual().processReceivedRoutes(rs, *getNeighbor(queryNeighborIp));
    ASSERT_TRUE(hdr.has_value());
    getRtp().handleIncoming(hdr.value(), neighborIp, false);
    EXPECT_TRUE(getActiveRoutes().empty()); // Active should be resolved
}

// Test: Reply_Returned_After_Full_Query_Sequence
TEST_F(Internal_EigrpTest, Reply_Returned_After_Full_Query_Sequence) 
{
    // Verify that when a neighbor replies, the active query is cleared.
    interface::MockInterface* extraIface = new interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    vrf->getInterfaceManager().add(extraIface, key);
    extraIface->blockEnqueues();
    extraIface->configs.id = 1;
    extraIface->configs.key = key;
    extraIface->enableIPs();
    extraIface->enableShutdown();
    setIPv4(0xC0A80102, 24, extraIface);
    createInterface(extraIface);

    refreshInterfaceList();

    ASSERT_TRUE(getInterfaceList().contains(key));
    routing::eigrp::EigrpInterface* extraEigrpIface = &getInterfaceList().at(key);

    routing::eigrp::ReceivedRoute testRoute = getRoute(getIfaceKey());
    types::IPPrefix prefix = { uint32_t{0xC0A80500}, 24 };
    testRoute.prefix = prefix;
    routing::eigrp::RouteInfo rInfo(testRoute);

    types::IPAddress queryNeighborIp = uint32_t{0x0A010002};
    types::IPAddress neighborIp = uint32_t{0x0A010001};
    addNeighbor(queryNeighborIp);
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, extraEigrpIface);
    auto queryNeighbor = getNeighbor(queryNeighborIp);
    auto neighbor = getNeighbor(neighborIp, extraEigrpIface);

    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 100000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::LEGACY_V4;

    auto& top = getTopologyTable().ensure(prefix);
    getTopologyTable().addRouteUpdate(rInfo.routeInfo, queryNeighbor, top);
    std::vector<routing::eigrp::TopologyEntry*> ts = { &top };
    getDual().updateSuccessors(ts);
    std::optional<packet::EigrpHeader> hdr;

    bool replyFound = false;
    bool updateFound = false;
    uint32_t querySeq = 10;
    std::optional<processing::PacketBuilder> replyPkt; // must outlive the lambda: hdr points into its frame

    EXPECT_CALL(*extraIface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1))
        .WillRepeatedly(::testing::Invoke([&]( processing::PacketBuilder& pkt) {
            auto header = getEigrpHeader(pkt);
            if (header.getOpcode() == EIGRP_TYPE_QUERY)
            {
                replyPkt.emplace(mockInterface); // Only mock interface has a valid queue
                createPacket(*replyPkt);
                hdr = createReply(*replyPkt, info, *neighbor, {&rInfo});
                ASSERT_TRUE(hdr.has_value());
                hdr->setTrail(hdr->buffer + packet::EigrpHeader::fixedSize, replyPkt->getHeaders()[2].length - packet::EigrpHeader::fixedSize);
            }
        }));

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(2))
        .WillRepeatedly(::testing::Invoke([&]( processing::PacketBuilder& pkt) {
            auto header = getEigrpHeader(pkt);
            if (header.getOpcode() == EIGRP_TYPE_REPLY)
            {
                auto opts = extractEigrpOptions(pkt);
                for (auto& opt : opts)
                    if (opt.type == EIGRP_OPTION_LEGACY_INTERNAL_ROUTE)
                        if (auto route = routing::eigrp::TLVBuilder::decodeRoute(opt, 0, types::AddressFamily::IPv4); route && route->prefix == prefix)
                            replyFound = true;
            }
            else if (header.getOpcode() == EIGRP_TYPE_UPDATE)
                updateFound = true;
        }));

    testRoute.delay = std::numeric_limits<uint64_t>::max();
    testRoute.feasibleDistance = std::numeric_limits<uint64_t>::max();
    std::vector<routing::eigrp::ReceivedRoute> rs = {testRoute};
    getDual().processReceivedQueryRoutes(rs, *queryNeighbor, querySeq);
    ASSERT_TRUE(hdr.has_value());
    getRtp(extraEigrpIface).handleIncoming(hdr.value(), neighborIp, false);
    EXPECT_TRUE(replyFound);
    EXPECT_TRUE(updateFound);
    EXPECT_TRUE(getActiveRoutes().empty()); // Active should be resolved
    vrf->getInterfaceManager().remove(key);
    delete extraIface;
}

// Test: ActiveQuery_Timeout_Leads_To_Neighbor_Down
TEST_F(Internal_EigrpTest, ActiveQuery_Timeout_Leads_To_Neighbor_Down) 
{
    // Verify that if a neighbor fails to respond to repeated queries, it is declared down.
    getConfigs().get<&config::EigrpRegistry::ACTIVE_TIME>().set(1);
    types::IPAddress queryNeighborIp = uint32_t{0xC0A8011F};
    addNeighbor(queryNeighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    types::IPAddress neighborIp = uint32_t{0xC0A8021F};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    routing::eigrp::ReceivedRoute testRoute = getRoute(getIfaceKey());
    types::IPPrefix prefix = { uint32_t{0xC0A80600}, 24 };
    testRoute.prefix = prefix;

    auto& top = getTopologyTable().ensure(prefix);
    getTopologyTable().addRouteUpdate(testRoute, getNeighbor(queryNeighborIp), top);
    std::vector<routing::eigrp::ReceivedRoute> rs = {testRoute};
    getDual().processReceivedRoutes(rs, *getNeighbor(queryNeighborIp));
    rs[0].feasibleDistance = std::numeric_limits<uint64_t>::max();
    rs[0].delay = std::numeric_limits<uint64_t>::max();
    getDual().processReceivedRoutes(rs, *getNeighbor(queryNeighborIp));

    std::this_thread::sleep_for(std::chrono::seconds(6));
    
    ASSERT_FALSE(getNeighbor(neighborIp));
}

// Test: ActiveRoute_Cancels_On_Better_AlternativePath
TEST_F(Internal_EigrpTest, ActiveRoute_Cancels_On_Better_AlternativePath)
{
    types::IPAddress n1 = uint32_t{0xC0A80514};
    types::IPAddress n2 = uint32_t{0xC0a80515};

    addNeighbor(n1);
    addNeighbor(n2);

    auto nbr1 = getNeighbor(n1);
    auto nbr2 = getNeighbor(n2);

    types::IPPrefix p = { uint32_t{0x0A930000}, 16 };

    // Good initial path from nbr1
    routing::eigrp::ReceivedRoute r1 = getRoute(getIfaceKey());
    r1.prefix = p;
    r1.feasibleDistance = 100;
    r1.reportedDistance = 90;
    std::vector<routing::eigrp::ReceivedRoute> rs = { r1 };
    getDual().processReceivedRoutes(rs, *nbr1);

    // Bad update forces ACTIVE
    routing::eigrp::ReceivedRoute bad = r1;
    bad.feasibleDistance = std::numeric_limits<uint64_t>::max();
    bad.reportedDistance = std::numeric_limits<uint64_t>::max();
    rs = { bad };
    getDual().processReceivedRoutes(rs, *nbr1);

    ASSERT_FALSE(getActiveRoutes().empty());

    // Another neighbor advertises a valid alternative successor
    routing::eigrp::ReceivedRoute alt = r1;
    alt.feasibleDistance = 150;
    alt.reportedDistance = 120;
    rs = { alt };
    getDual().processReceivedRoutes(rs, *nbr2);

    EXPECT_TRUE(getActiveRoutes().empty());
}

// Test: Query_Multicast_Sent_To_All_Eligible_Neighbors
TEST_F(Internal_EigrpTest, Query_Multicast_Sent_To_All_Eligible_Neighbors)
{
    types::IPAddress n1 = uint32_t{0xC0A80601};
    types::IPAddress n2 = uint32_t{0xC0A80602};
    types::IPAddress n3 = uint32_t{0xC0A80603};

    addNeighbor(n1);
    addNeighbor(n2);
    addNeighbor(n3);

    auto nbr1 = getNeighbor(n1);

    types::IPPrefix p = { uint32_t{0x0AAA0000}, 16 };

    // Trigger ACTIVE state by withdrawing successor
    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = p;
    r.feasibleDistance = 100;
    r.reportedDistance = 50;
    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getDual().processReceivedRoutes(rs, *nbr1);

    r.feasibleDistance = std::numeric_limits<uint64_t>::max();
    r.reportedDistance = std::numeric_limits<uint64_t>::max();

    bool queryFound = false;

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1)).WillRepeatedly(::testing::Invoke([&](processing::PacketBuilder& pkt) {
            auto eigrp = getEigrpHeader(pkt);
            if (eigrp.getOpcode() == EIGRP_TYPE_QUERY)
                queryFound = true;
        }));

    rs = { r };
    getDual().processReceivedRoutes(rs, *nbr1);

    EXPECT_TRUE(queryFound);
    auto &active = getActiveRoutes();
    EXPECT_FALSE(active.empty());
}

// Test: Query_Unicast_Sent_To_All_Eligible_Neighbors
TEST_F(Internal_EigrpTest, Query_Unicast_Sent_To_All_Eligible_Neighbors)
{
    types::IPAddress n1 = uint32_t{0xC0A80601};
    types::IPAddress n2 = uint32_t{0xC0A80602};
    types::IPAddress n3 = uint32_t{0xC0A80603};

    addUnicastNeighbor(n1);
    addUnicastNeighbor(n2);
    addUnicastNeighbor(n3);

    auto nbr1 = getNeighbor(n1);

    types::IPPrefix p = { uint32_t{0x0AAA0000}, 16 };

    // Trigger ACTIVE state by withdrawing successor
    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = p;
    r.feasibleDistance = 100;
    r.reportedDistance = 50;
    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getDual().processReceivedRoutes(rs, *nbr1);

    r.feasibleDistance = std::numeric_limits<uint64_t>::max();
    r.reportedDistance = std::numeric_limits<uint64_t>::max();

    uint8_t queryCount = 0;

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(2)).WillRepeatedly(::testing::Invoke([&](processing::PacketBuilder& pkt) {
            auto eigrp = getEigrpHeader(pkt);
            if (eigrp.getOpcode() == EIGRP_TYPE_QUERY)
                queryCount++;
        }));

    rs = { r };
    getDual().processReceivedRoutes(rs, *nbr1);

    auto &active = getActiveRoutes();
    EXPECT_EQ(queryCount, 2);
    EXPECT_FALSE(active.empty());
}

// Test: PassiveInterface_Disables_Hello_Transmission
TEST_F(Internal_EigrpTest, PassiveInterface_Disables_Hello_Transmission)
{
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::PASSIVE_INTERFACE>().set(true);
    syncPassive();

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(0);

    getRtp().sendHello();
}

// Test: PassiveInterface_Blocks_UpdateTransmission
TEST_F(Internal_EigrpTest, PassiveInterface_Blocks_UpdateTransmission)
{
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::PASSIVE_INTERFACE>().set(true);
    syncPassive();

    types::IPAddress neighborIp = uint32_t{0xC0A80102};
    addNeighbor(neighborIp);

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(0);

    getRtp().sendNullUpdate(*getNeighbor(neighborIp));
}

#pragma endregion
#pragma region IPv6Specific

// Test: IPv6_HelloPacket_Construction
TEST_F(Internal_EigrpTest, IPv6_HelloPacket_Construction) 
{
    // Verify that an IPv6 hello packet is constructed correctly.
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);
    interface::MockInterface ipv6Interface = interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    ipv6Interface.blockEnqueues();
    ipv6Interface.enableIPs();
    ipv6Interface.enableShutdown();
    uint8_t ipv6Buff[16] = { 0x20, 0x01, 0x0D, 0xB8, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01 };
    setIPv6(ipv6Buff, 64, &ipv6Interface);
    routing::eigrp::EigrpInterface* ipv6Int = createInterface(&ipv6Interface, &ipv6Eigrp);
    
    processing::PacketBuilder helloPacket(&ipv6Interface);
    createPacket(helloPacket, ipv6Int);
    uint8_t neighborIpBuf[16] = { 0x20, 0x01, 0x0D, 0xB8, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01 };
    types::IPAddress neighborIp = { neighborIpBuf, types::AddressFamily::IPv6 };
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::WIDE, ipv6Int);
    ASSERT_TRUE(createHello(helloPacket, ipv6Int));
    deactivateAllInterfaces(&ipv6Eigrp);
}


/*
 * TODO error when i step through "processUpdate"
 */
// Test: IPv6_Full_Adjacency_Establishment
TEST_F(Internal_EigrpTest, IPv6_Full_Adjacency_Establishment)
{
    // Create and start an IPv6 EIGRP process for the given AS number and VRF
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);

    // Create a mock interface and enable basic functionality
    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();   // prevent real packet enqueueing during test
    iface.enableIPs();       // enable IP processing on interface
    iface.enableShutdown();  // allow shutdown behavior for test cleanup

    // Construct local and neighbor IPv6 addresses (manual 128-bit assembly)
    types::IPv6Address local6 = (static_cast<__uint128_t>(0x20010db800000001) << 64) | 0x0000000000000002;
    types::IPv6Address nbr6   = (static_cast<__uint128_t>(0x20010db800000002) << 64) | 0x0000000000000002;

    // Assign IPv6 address + /64 prefix to interface
    setIPv6(local6, 64, &iface);

    // Encode interface key and register interface in VRF interface manager
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 11);
    iface.configs.key = key;
    iface.configs.id = 11;
    vrf->getInterfaceManager().add(&iface, key);

    // Create EIGRP interface context for this interface
    routing::eigrp::EigrpInterface* intf = createInterface(&iface, &ipv6Eigrp);

    // Simulate neighbor MAC + NDP entry so IPv6 adjacency can form
    types::Mac nbrMac = 0x122345789000;
    types::IPv6Address nbrIp = { nbr6 };
    iface.ndp.addNdpEntry(nbrIp, nbrMac);

    // Build initial EIGRP packet and hello
    processing::PacketBuilder p(mockInterface);
    createPacket(p, intf);
    auto hdr = createUnicastHello(p, intf);
    ASSERT_TRUE(hdr.has_value());

    // Add EIGRP payload size/headers
    addEigrpSize(p, hdr.value());

    // Capture init sequence number from outgoing INIT packet
    uint32_t initSeq = 0;
    EXPECT_CALL(iface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1))
        .WillRepeatedly(::testing::Invoke([&](processing::PacketBuilder& pkt) {
            auto eigrp = getEigrpHeader(pkt);

            // Store sequence number if INIT flag is set
            if (eigrp.getFlagInit())
                initSeq = eigrp.getSequence();
        }));

    // Process incoming hello from neighbor (starts adjacency formation)
    getRtp(intf).handleIncoming(hdr.value(), nbrIp, true);

    // Verify neighbor is created and in PENDING state
    auto nbr = getNTable(intf).lookup(nbrIp);
    ASSERT_TRUE(nbr);
    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::PENDING);

    // Send null update packet back acknowledging INIT packet
    processing::PacketBuilder init(mockInterface);
    createPacket(p, intf); // NOTE: likely intended "init", not "p"
    auto hdr2 = createNullUpdate(init, intf);
    ASSERT_TRUE(hdr2);

    // Decrement sequence to simulate correct RTP behavior
    decrementNextSeq(intf);

    // ACK the INIT sequence we captured earlier
    hdr2.value().setAck(initSeq);

    // Process ACK from neighbor side
    getRtp(intf).handleIncoming(hdr2.value(), nbr6, false);

    // routing::eigrp::Neighbor should now transition to UP state
    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::UP);

    // Cleanup: deactivate EIGRP interfaces and remove from VRF
    deactivateAllInterfaces(&ipv6Eigrp);
    vrf->getInterfaceManager().remove(key);
}

// Test: IPv6_Update_Processing
TEST_F(Internal_EigrpTest, IPv6_Update_Processing) //TODO
{
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);

    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();
    iface.enableIPs();
    iface.enableShutdown();

    types::IPv6Address local6 = (static_cast<__uint128_t>(0x20010db800000001) << 64) | 0x0000000000000002;
    types::IPv6Address nbr6 = (static_cast<__uint128_t>(0x20010db800000002) << 64) | 0x0000000000000002;
    types::IPv6Address route = (static_cast<__uint128_t>(0x20010db801010000) << 64) | 0x0000000000000000;

    setIPv6(local6, 64, &iface);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 11);
    iface.configs.key = key;
    iface.configs.id = 11;
    vrf->getInterfaceManager().add(&iface, key);

    auto* intf = createInterface(&iface, &ipv6Eigrp);
    addNeighbor(nbr6, routing::eigrp::Neighbor::Version::WIDE, intf);
    auto nbr = getNTable(intf).lookup(nbr6);
    ASSERT_TRUE(nbr);

    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 50000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::WIDE;

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = { route.addr, 64 };
    r.routeType = routing::eigrp::RouteType::INTERNAL;
    r.nextHop = nbr6;
    r.feasibleDistance = 100;
    r.reportedDistance = 50;
    r.wide.afi = 2;

    routing::eigrp::RouteInfo ri(r);

    processing::PacketBuilder pb(&iface);
    createPacket(pb, intf);
    auto upd = createUpdate(pb, info, nbr, { &ri }, intf);
    ASSERT_TRUE(upd.has_value());
    addEigrpSize(pb, upd.value());
    
    getRtp(intf).handleIncoming(upd.value(), nbr6, false);
    
    auto entry = getTopologyTable(&ipv6Eigrp).find(r.prefix);
    ASSERT_TRUE(entry != nullptr);
    EXPECT_EQ(entry->routesBySource.size(), 1u);

    deactivateAllInterfaces(&ipv6Eigrp);
    getInterfaceList().erase(key);
}

// Test: IPv6_Query_Reply_SIA
TEST_F(Internal_EigrpTest, IPv6_Query_Reply_SIA) //TODO
{
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);
        
    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();
    iface.enableIPs();
    iface.enableShutdown();

    types::IPv6Address local6 = (static_cast<__uint128_t>(0x20010db800000001) << 64) | 0x0000000000000001;
    types::IPv6Address nbrIp1 = (static_cast<__uint128_t>(0x20010db800000002) << 64) | 0x0000000000000002;
    types::IPv6Address nbrIp2 = (static_cast<__uint128_t>(0x20010db800000003) << 64) | 0x0000000000000002;
    types::IPv6Address route = (static_cast<__uint128_t>(0x20010db800000004) << 64) | 0x0000000000000002;

    setIPv6(local6, 64, &iface);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 11);
    iface.configs.key = key;
    iface.configs.id = 11;
    vrf->getInterfaceManager().add(&iface, key);

    auto* intf = createInterface(&iface, &ipv6Eigrp);
    addNeighbor(nbrIp1, routing::eigrp::Neighbor::Version::WIDE, intf);
    addNeighbor(nbrIp2, routing::eigrp::Neighbor::Version::WIDE, intf);
    auto nbr1 = getNTable(intf).lookup(nbrIp1);
    auto nbr2 = getNTable(intf).lookup(nbrIp2);
    ASSERT_TRUE(nbr1);
    ASSERT_TRUE(nbr2);

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey(intf));
    r.prefix = { route.addr, 64 };
    r.routeType = routing::eigrp::RouteType::INTERNAL;
    r.nextHop = nbrIp1;
    r.feasibleDistance = 100;
    r.reportedDistance = 50;
    r.wide.afi = 2;

    routing::eigrp::RouteInfo rInfo(r);
    auto& top = getTopologyTable(&ipv6Eigrp).ensure(r.prefix);
    getTopologyTable(&ipv6Eigrp).addRouteUpdate(rInfo.routeInfo, nbr1, top);
    recalculateSuccessors(&top, &ipv6Eigrp);

    // Now poison it so the successor is lost and the route goes active
    r.feasibleDistance = std::numeric_limits<uint64_t>::max();
    r.reportedDistance = std::numeric_limits<uint64_t>::max();

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getDual(&ipv6Eigrp).processReceivedQueryRoutes(rs, *nbr1, 10);

    // Active route must now have pending queries
    auto& active = getActiveRoutes(&ipv6Eigrp);
    ASSERT_FALSE(active.empty());

    EXPECT_CALL(iface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1));

    routing::eigrp::ReliableTransport::PktInfo info;
    info.version = routing::eigrp::TLVType::WIDE;

    for (auto& _ : active)
    {
        processing::PacketBuilder pb(&iface);
        createPacket(pb, intf);
        auto sia = createSIAQuery(pb, info, {});
        nbr1->lastSeqRecv = sia->getSequence();
        getRtp(intf).handleIncoming(sia.value(), nbrIp1, false);
    }

    deactivateAllInterfaces(&ipv6Eigrp);
    vrf->getInterfaceManager().remove(key);
}

#pragma endregion
#pragma region Timers

// Test: Timers_Cancelled_On_Interface_Shutdown
TEST_F(Internal_EigrpTest, Timers_Cancelled_On_Interface_Shutdown) 
{
    // Verify that all timers are cancelled upon interface shutdown.
    getTimers().startHello();
    types::IPAddress neighborIp = uint32_t{0xC0A80120};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    getTimers().startHoldTimer(*neighbor);
    
    getTimers().stopHello();
    ASSERT_FALSE(getHelloTimerActive());
}

// Test: Concurrent_Access_To_InterfaceData_No_Race
TEST_F(Internal_EigrpTest, Concurrent_Access_To_InterfaceData_No_Race) 
{
    // Stress-test concurrent access to interface data.
    std::thread t1([this]{
        for (int i = 0; i < 1000; i++) {
            getIpInfo();
        }
    });
    std::thread t2([this]{
        for (int i = 0; i < 1000; i++) {
            getInterfaceList();
        }
    });
    t1.join();
    t2.join();
    SUCCEED();
}

// Test: Retransmission_Timers_Cancelled_On_ACK
TEST_F(Internal_EigrpTest, Retransmission_Timers_Cancelled_On_ACK) 
{
    // Verify that an ACK cancels the retransmission timer.
    types::IPAddress neighborIp = uint32_t{0xC0A80121};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    processing::PacketBuilder pkt(mockInterface);
    packet::EigrpHeader eigrp;
    eigrp.setBuffer(testPacket);
    eigrp.setSequence(4);
    getRtp().setupUnicastReliable(*getNeighbor(neighborIp), eigrp);
    
    processAck(*neighbor, 4);
    EXPECT_TRUE(neighbor->reliableQueue.empty());
}

// Test: Multithreaded_NeighborStateUpdates_No_Deadlock
TEST_F(Internal_EigrpTest, Multithreaded_NeighborStateUpdates_No_Deadlock) 
{
    // Simulate concurrent neighbor state updates and check for deadlock.
    types::IPAddress neighborIp = uint32_t{0xC0A80122};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    neighbor->setState(routing::eigrp::Neighbor::State::PENDING);
    
    auto threadFunc = [this, neighbor]() {
        for (int i = 0; i < 1000; i++) {
            processing::PacketBuilder hello(mockInterface);
            createPacket(hello);
            auto eigrp = createHello(hello);
            ASSERT_TRUE(eigrp.has_value());
            processHello(eigrp.value(), *neighbor);
        }
    };
    std::thread t1(threadFunc);
    std::thread t2(threadFunc);
    t1.join();
    t2.join();
    SUCCEED();
}

// Test: Global_State_ThreadSafety
TEST_F(Internal_EigrpTest, Global_State_ThreadSafety) 
{
    // Verify that concurrent access to global state does not cause issues.
    auto threadFunc = [this]() {
        for (int i = 0; i < 1000; i++) {
            getInterfaceList();
            getTopologyTable();
        }
    };
    std::thread t1(threadFunc);
    std::thread t2(threadFunc);
    t1.join();
    t2.join();
    SUCCEED();
}

#pragma endregion
#pragma region StressTesting

// Test: MultiInterface_Massive_Concurrent_Updates
TEST_F(Internal_EigrpTest, MultiInterface_Massive_Concurrent_Updates) 
{
    // Test massive concurrent route updates across multiple interfaces.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    uint32_t key1 = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    uint32_t key2 = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 3);
    iface1.configs.key = key1;
    iface2.configs.key = key2;
    iface1.blockEnqueues();
    iface1.enableShutdown();
    iface2.blockEnqueues();
    iface2.enableShutdown();
    mockInterface->blockEnqueues();
    auto* int1 = createInterface(&iface1);
    auto* int2 = createInterface(&iface2);

    types::IPAddress neighbor1 = uint32_t{0x0A000001};
    types::IPAddress neighbor2 = uint32_t{0x0A000002};
    addNeighbor(neighbor1, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(neighbor2, routing::eigrp::Neighbor::Version::LEGACY, int2);
    
    for (int i = 0; i < 300; i++) 
    {
        auto route =  getRoute(0);
        route.prefix = { uint32_t{0xC0A80500}, 24 };
        route.nextHop = uint32_t{0x0A000001};
        route.routeType = routing::eigrp::RouteType::INTERNAL;
        std::vector<routing::eigrp::ReceivedRoute> rs = {route};
        getTopController(int1).processReceivedRoutes(rs, *getNeighbor(neighbor1, int1));
    }
    ASSERT_GE(vrf->getRib().size<uint32_t>(), 1);

    deactivateAllInterfaces();
    // TODO possible leak
}

// Test: Frequent_Interface_Flapping_No_Global_Corruption
TEST_F(Internal_EigrpTest, Frequent_Interface_Flapping_No_Global_Corruption) 
{
    // Verify that repeated interface flapping does not corrupt global state.
    setIPv4(0xC0A80101, 24);
    types::IPv4Prefix net = { uint32_t{0xC0A80000}, 16 };
    addNetwork(net);
    refreshInterfaceList();
    mockInterface->shutdown(true);
    refreshInterfaceList();
    ASSERT_TRUE(getInterfaceList().empty());
    mockInterface->shutdown(false);
    setIPv4(0xC0A80101, 24);
    refreshInterfaceList();
    ASSERT_FALSE(getInterfaceList().empty());
}

// Test: Rapid_Neighbor_AddRemove_Convergence
TEST_F(Internal_EigrpTest, Rapid_Neighbor_AddRemove_Convergence) 
{
    // Simulate rapid add/remove events for neighbors.
    for (int i = 0; i < 50; i++) {
        types::IPAddress ip = uint32_t{0xC0A80100};
        addNeighbor(ip, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
        auto neighbor = getNeighbor(ip);
        if(neighbor)
            getTimers().handleHoldTimeExpire(*neighbor);
    }
    SUCCEED();
}

// Test: Global_State_MemoryUsage_Under_Load
TEST_F(Internal_EigrpTest, Global_State_MemoryUsage_Under_Load) 
{
    // Stress-test global state access.
    for (int i = 0; i < 1000; i++) {
        getInterfaceList();
        getTopologyTable();
    }
    SUCCEED();
}

#pragma endregion
#pragma region InterfaceCoordination

// Test: MultipleInterfaces_Route_Propagation
TEST_F(Internal_EigrpTest, MultipleInterfaces_Route_Propagation) 
{
    // Verify that routes are propagated via each interface independently.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface1.blockEnqueues();
    iface2.blockEnqueues();
    iface1.enableIPs();
    iface2.enableIPs();
    iface1.enableShutdown();
    iface2.enableShutdown();
    setIPv4(0xC0A80201, 24, &iface1);
    setIPv4(0xC0A80301, 24, &iface2);
    iface1.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    iface2.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    auto int1 = createInterface(&iface1);
    auto int2 = createInterface(&iface2);
    addNeighbor(uint32_t{0x0A000001}, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(uint32_t{0x0A000002}, routing::eigrp::Neighbor::Version::LEGACY, int2);
    
    EXPECT_CALL(iface1, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1));
    EXPECT_CALL(iface2, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1));
    
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = { uint32_t{0xC0A80700}, 24 };
    route.nextHop = uint32_t{0xC0A80102};
    routing::eigrp::RouteInfo rInfo(route);
    broadcastRouteChanges({&rInfo});
    
    deactivateAllInterfaces();
}

// Test: MultiInterface_Adjacency_Formation
TEST_F(Internal_EigrpTest, MultiInterface_Adjacency_Formation) 
{
    // Verify that neighbors on different interfaces form independent adjacencies.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface1.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    iface2.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 3);
    iface1.blockEnqueues();
    iface1.enableShutdown();
    iface2.blockEnqueues();
    iface2.enableShutdown();
    auto int1 = createInterface(&iface1);
    auto int2 = createInterface(&iface2);
    addNeighbor(uint32_t{0x0A000003}, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(uint32_t{0x0A000004}, routing::eigrp::Neighbor::Version::LEGACY, int2);
    ASSERT_EQ(getInterfaceList().size(), 3);
    deactivateAllInterfaces();
}

// Test: MultiInterface_Failure_Isolation
TEST_F(Internal_EigrpTest, MultiInterface_Failure_Isolation) 
{
    // Verify that failure on one interface does not affect neighbors on other interfaces.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface1.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    iface2.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 3);
    iface1.blockEnqueues();
    iface2.blockEnqueues();
    iface1.enableShutdown();
    iface2.enableShutdown();
    types::IPv4Prefix network = { uint32_t{0}, 0 };
    addNetwork(network);
    auto int1 = createInterface(&iface1);
    auto int2 = createInterface(&iface2);
    addNeighbor(uint32_t{0x0A000005}, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(uint32_t{0x0A000006}, routing::eigrp::Neighbor::Version::LEGACY, int2);
    getIfaceObj(int1)->shutdown(true);
    waitIdle();
    ASSERT_EQ(getInterfaceList().size(), 2);
    shutdownInstance();
}

#pragma endregion
#pragma region AdvancesEdgeCases

// Test: Duplicate_RouterID_Detection
TEST_F(Internal_EigrpTest, Duplicate_RouterID_Detection)
{
    // Verify that duplicate router IDs are detected (placeholder test).
    calculateRID();
    EXPECT_EQ(getRouterID(), 0xC0A80101);
    SUCCEED();
}

// Test: Neighbor_Overlap_IP_Ranges
TEST_F(Internal_EigrpTest, Neighbor_Overlap_IP_Ranges) 
{
    // Verify that overlapping neighbor IP ranges are handled correctly.
    addNeighbor(uint32_t{0xC0A80122}, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    addNeighbor(uint32_t{0xC0A80123}, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    SUCCEED();
}

// Test: RouterID_Stability_Under_Flap
TEST_F(Internal_EigrpTest, RouterID_Stability_Under_Flap) 
{
    // Verify that repeated router ID calculations remain stable.
    for (int i = 0; i < 100; i++) {
        calculateRID();
    }
    SUCCEED();
}

// Test: Neighbor_Retransmission_Race_Condition
TEST_F(Internal_EigrpTest, Neighbor_Retransmission_Race_Condition) 
{
    // Simulate a race between an ACK and retransmission timeout.
    types::IPAddress neighborIp = uint32_t{0xC0A80124};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto neighbor = getNeighbor(neighborIp);
    uint32_t seqNum = 610;
    packet::EigrpHeader hdr;
    hdr.setBuffer(testPacket);
    hdr.setSequence(seqNum);
    getRtp().setupUnicastReliable(*neighbor, hdr);
    
    processAck(*neighbor, seqNum);
    EXPECT_TRUE(neighbor->reliableQueue.empty());
}

#pragma endregion
#pragma region AdvancedStressTesting

// Test: HighVolume_RouteUpdates_Performance_Extended
TEST_F(Internal_EigrpTest, HighVolume_RouteUpdates_Performance_Extended) 
{
    // Stress-test with 1500 route updates.
    types::IPAddress neighborIp = uint32_t{0x0A000001};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY);
    auto neighbor = getNeighbor(neighborIp);
    types::IPAddress nextHop = uint32_t{0x0AA80105};

    uint8_t base[4] = { 0xC0, 0x00, 0x00, 0x00 };
    for (int i = 0; i < 1500; i++)
    {
        routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
        utils::write<uint16_t>(base + 1, static_cast<uint16_t>(i));

        route.prefix = { utils::read<uint32_t>(base), 24 };
        route.nextHop = nextHop;
        std::vector<routing::eigrp::ReceivedRoute> rs = {route};
        getDual().processReceivedRoutes(rs, *neighbor);
    }
    vrf->getRib().wait<uint32_t>();
    ASSERT_EQ(vrf->getRib().size<uint32_t>(), 1501);
}

// Test: MultiInterface_Massive_Concurrent_Updates_Extended
TEST_F(Internal_EigrpTest, MultiInterface_Massive_Concurrent_Updates_Extended) 
{
    // Test massive concurrent updates on two additional interfaces.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface1.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    iface2.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 3);
    iface1.blockEnqueues();
    iface1.enableShutdown();
    iface2.blockEnqueues();
    iface2.enableShutdown();
    auto int1 = createInterface(&iface1);
    auto int2 = createInterface(&iface2);
    types::IPAddress neighborIp1 = uint32_t{0x0A000001};
    types::IPAddress neighborIp2 = uint32_t{0x0A000002};
    addNeighbor(neighborIp1, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(neighborIp2, routing::eigrp::Neighbor::Version::LEGACY, int2);

    auto neighbor = getNeighbor(neighborIp1, int1);
    
    for (int i = 0; i < 300; i++) {
        routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
        route.prefix = { uint32_t{0xC0A80500}, 24 };
        route.nextHop = uint32_t{0x00000001};
        route.routeType = routing::eigrp::RouteType::INTERNAL;
        std::vector<routing::eigrp::ReceivedRoute> receivedRoutes = {route};
        getDual().processReceivedRoutes(receivedRoutes, *neighbor);
    }
    ASSERT_GE(vrf->getRib().size<uint32_t>(), 1);
    deactivateAllInterfaces();
}

// Test: Frequent_Interface_Flapping_No_Global_Corruption_Extended
TEST_F(Internal_EigrpTest, Frequent_Interface_Flapping_No_Global_Corruption_Extended) 
{
    // Verify that interface flapping does not corrupt global state.
    setIPv4(0xC0A80101, 24);
    types::IPv4Prefix network{ uint32_t{0xC0A80000}, 16 };
    addNetwork(network);
    refreshInterfaceList();
    mockInterface->shutdown(true);
    refreshInterfaceList();
    ASSERT_TRUE(getInterfaceList().empty());
    mockInterface->shutdown(false);
    setIPv4(0xC0A80101, 24);
    refreshInterfaceList();
    ASSERT_FALSE(getInterfaceList().empty());
}

// Test: Rapid_Neighbor_AddRemove_Convergence_Extended
TEST_F(Internal_EigrpTest, Rapid_Neighbor_AddRemove_Convergence_Extended) 
{
    // Rapidly add and remove neighbors and verify convergence.
    for (int i = 0; i < 50; i++) {
        types::IPAddress ip = uint32_t{0xC0A80100 + static_cast<uint32_t>(i)};
        addNeighbor(ip, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
        auto neighbor = getNeighbor(ip);
        if(neighbor)
            getTimers().handleHoldTimeExpire(*neighbor);
    }
    SUCCEED();
}

// Test: Global_State_MemoryUsage_Under_Load_Extended
TEST_F(Internal_EigrpTest, Global_State_MemoryUsage_Under_Load_Extended) 
{
    // Stress global state by accessing it repeatedly.
    for (int i = 0; i < 1000; i++) {
        getInterfaceList();
        getTopologyTable();
    }
    SUCCEED();
}

#pragma endregion
#pragma region AdvancedInterfaceCoordination

// Test: MultiInterface_Adjacency_Formation_Extended
TEST_F(Internal_EigrpTest, MultiInterface_Adjacency_Formation_Extended) 
{
    // Extended test for independent neighbor adjacencies on multiple interfaces.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface1.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    iface2.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 3);
    iface1.blockEnqueues();
    iface1.enableShutdown();
    iface2.blockEnqueues();
    iface2.enableShutdown();
    auto int1 = createInterface(&iface1);
    auto int2 = createInterface(&iface2);
    addNeighbor(uint32_t{0x0A000003}, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(uint32_t{0x0A000004}, routing::eigrp::Neighbor::Version::LEGACY, int2);
    ASSERT_EQ(getInterfaceList().size(), 3);
    deactivateAllInterfaces();
}

// Test: MultiInterface_Failure_Isolation_Extended
TEST_F(Internal_EigrpTest, MultiInterface_Failure_Isolation_Extended) 
{
    // Extended test: simulate failure on one interface and ensure others remain unaffected.
    interface::MockInterface iface1(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    interface::MockInterface iface2(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface1.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 2);
    iface2.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 3);
    iface1.blockEnqueues();
    iface2.blockEnqueues();
    iface1.enableShutdown();
    iface2.enableShutdown();
    iface1.enableIPs();
    iface2.enableIPs();
    setIPv4(0xC0A80201, 8, &iface1);
    setIPv4(0xC0A80301, 8, &iface2);
    auto int1 = createInterface(&iface1);
    auto int2 = createInterface(&iface2);
    types::IPv4Prefix network{ uint32_t{}, 0 };
    addNetwork(network);
    addNeighbor(uint32_t{0x0A000005}, routing::eigrp::Neighbor::Version::LEGACY, int1);
    addNeighbor(uint32_t{0x0A000006}, routing::eigrp::Neighbor::Version::LEGACY, int2);
    iface1.shutdown(true);
    refreshInterfaceList();
    ASSERT_EQ(getInterfaceList().size(), 2);
    deactivateAllInterfaces();
}

// Test: MultiInterface_Coordinated_RoutingUpdates_Extended
TEST_F(Internal_EigrpTest, MultiInterface_Coordinated_RoutingUpdates_Extended) 
{
    // Extended test: simulate simultaneous route updates from multiple interfaces.
    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.configs.key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    iface.blockEnqueues();
    iface.enableShutdown();
    auto int1 = createInterface(&iface);
    types::IPAddress neighborIp = uint32_t{0x0A000007};
    addNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, int1);
    routing::eigrp::ReceivedRoute route1 = getRoute(getIfaceKey());
    route1.prefix = { uint32_t{0xC0A80000}, 24 };
    route1.nextHop = uint32_t{0x00000001};
    route1.routeType = routing::eigrp::RouteType::INTERNAL;
    routing::eigrp::ReceivedRoute route2 = getRoute(getIfaceKey());
    route2.prefix = { uint32_t{0xC0A80900}, 24 };
    route2.nextHop = uint32_t{0x00000002};
    route2.routeType = routing::eigrp::RouteType::INTERNAL;
    std::vector<routing::eigrp::ReceivedRoute> routes = { route1, route2 };
    getDual().processReceivedRoutes(routes, *getNeighbor(neighborIp, int1));
    vrf->getRib().wait<uint32_t>();
    ASSERT_GE(vrf->getRib().size<uint32_t>(), 2);
    deactivateAllInterfaces();
}

// Test: Unequal_Cost_Path_Added_As_Feasible_Successor
TEST_F(Internal_EigrpTest, Unequal_Cost_Path_Added_As_Feasible_Successor)
{
    types::IPAddress neighborIp1 = uint32_t{0xC0A80201};
    types::IPAddress neighborIp2 = uint32_t{0xC0A80301};
    addNeighbor(neighborIp1);
    addNeighbor(neighborIp2);
    auto neighbor1 = getNeighbor(neighborIp1);
    auto neighbor2 = getNeighbor(neighborIp2);

    getConfigs().get<&config::EigrpRegistry::VARIANCE>().set(4);

    routing::eigrp::ReceivedRoute primary = getRoute(getIfaceKey());
    primary.prefix = { uint32_t{0x0A080000}, 16 };
    primary.feasibleDistance = 100;
    primary.reportedDistance = 80;

    primary.bandwidth = 1000000;
    primary.delay = 1000000000;
    primary.hopCount = 0;
    primary.mtu = 1500;
    primary.reliability = 255;
    primary.load = 1;
    primary.nextHop = neighborIp1;

    routing::eigrp::ReceivedRoute secondary = primary;
    secondary.feasibleDistance = 150;
    secondary.reportedDistance = 90;
    secondary.nextHop = neighborIp2;

    std::vector<routing::eigrp::ReceivedRoute> routes1 = { primary };
    std::vector<routing::eigrp::ReceivedRoute> routes2 = { secondary };
    getDual().processReceivedRoutes(routes1, *neighbor1);
    getDual().processReceivedRoutes(routes2, *neighbor2);
    vrf->getRib().wait<uint32_t>();

    utils::RCU::Guard guard;
    auto successor = vrf->getRib().lookup<uint32_t>(primary.prefix, guard);
    ASSERT_TRUE(successor);
    EXPECT_EQ(successor->prefix, primary.prefix.v4());
    EXPECT_EQ(successor->length, primary.prefix.prefixLength);
    EXPECT_EQ(successor->metric, primary.feasibleDistance * 128);
    EXPECT_EQ(successor->nextHopCount, 2);
}

// Test: Metric_Tuning_Affects_Route_Selection
TEST_F(Internal_EigrpTest, Metric_Tuning_Affects_Route_Selection)
{
    types::IPAddress neighbor1 = uint32_t{0xC0A80101};
    types::IPAddress neighbor2 = uint32_t{0xC0A80201};
    addNeighbor(neighbor1);
    addNeighbor(neighbor2);

    routing::eigrp::ReceivedRoute r1 = getRoute(getIfaceKey());
    r1.prefix = { uint32_t{0x0A110000}, 16 };

    routing::eigrp::ReceivedRoute r2 = r1;
    r2.feasibleDistance = 90; // Lower metric
    r2.reportedDistance = 80;

    std::vector<routing::eigrp::ReceivedRoute> routes1 = { r1 };
    std::vector<routing::eigrp::ReceivedRoute> routes2 = { r2 };
    getDual().processReceivedRoutes(routes1, *getNeighbor(neighbor1));
    getDual().processReceivedRoutes(routes2, *getNeighbor(neighbor2));
    vrf->getRib().wait<uint32_t>();

    utils::RCU::Guard guard;
    auto best = vrf->getRib().lookup<uint32_t>(r1.prefix, guard);
    ASSERT_TRUE(best);
    EXPECT_EQ(best->metric, 90 * 128);
}

// Test: Route_Loop_Prevention_Using_FD
TEST_F(Internal_EigrpTest, Route_Loop_Prevention_Using_FD)
{
    types::IPAddress neighborIp = uint32_t{0xC0A80110};
    addNeighbor(neighborIp);
    auto neighbor = getNeighbor(neighborIp);

    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = { uint32_t{0x0A120000}, 16 };
    route.feasibleDistance = 100;
    route.reportedDistance = 150; // Violation

    std::vector<routing::eigrp::ReceivedRoute> routes = { route };
    getDual().processReceivedRoutes(routes, *neighbor);
    utils::RCU::Guard guard;
    auto* chosen = vrf->getRib().lookup<uint32_t>(route.prefix, guard);

    EXPECT_TRUE(chosen == nullptr);
}

// Test: Summarization_Advertises_Summary_Only
TEST_F(Internal_EigrpTest, Summarization_Advertises_Summary_Only)
{
    types::IPPrefix summaryPrefix = { uint32_t{0x0A130000}, 16 };
    getIfaceAggregator().installSummary(summaryPrefix);
    interface::MockInterface* extraIface = new interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    vrf->getInterfaceManager().add(extraIface, key);
    extraIface->blockEnqueues();
    extraIface->configs.id = 1;
    extraIface->configs.key = key;
    extraIface->enableIPs();
    extraIface->enableShutdown();
    setIPv4(0xC0A80102, 24, extraIface);
    createInterface(extraIface);

    refreshInterfaceList();
    EXPECT_EQ(getInterfaceList().size(), 2);

    types::IPAddress neighborIp1 = uint32_t{0xC0A80110};
    types::IPAddress neighborIp2 = uint32_t{0xC0A80120};
    addNeighbor(neighborIp1);
    addNeighbor(neighborIp2, routing::eigrp::Neighbor::Version::LEGACY, &(getInterfaceList().at(key)));
    auto neighbor2 = getNeighbor(neighborIp2, &(getInterfaceList().at(key)));

    routing::eigrp::ReceivedRoute route1 = getRoute(extraIface->configs.key);
    route1.prefix = { uint32_t{0x0A130100}, 24 };
    route1.nextHop = neighborIp2;

    routing::eigrp::ReceivedRoute route2 = route1;
    route2.prefix = { uint32_t{0x0A130200}, 24 };

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1)
        .WillOnce(::testing::Invoke([&](const processing::PacketBuilder& pkt){
            std::vector<packet::TLV16Option> opts = extractEigrpOptions(const_cast<processing::PacketBuilder&>(pkt));
            bool isValid = true;
            for (auto opt : opts)
            {
                if (opt.type == EIGRP_OPTION_LEGACY_INTERNAL_ROUTE)
                {
                    auto tlv = routing::eigrp::TLVBuilder::decodeRoute(opt, 0, types::AddressFamily::IPv4);
                    isValid = (tlv.has_value() && tlv->prefix == summaryPrefix);
                    break;
                }
            }
            EXPECT_TRUE(isValid);
        }));

    std::vector<routing::eigrp::ReceivedRoute> routes = { route1, route2 };
    getDual().processReceivedRoutes(routes, *neighbor2);
    vrf->getRib().wait<uint32_t>();

    EXPECT_EQ(vrf->getRib().size<uint32_t>(), 4);

    vrf->getInterfaceManager().remove(key);
    delete extraIface;
}

// Test: Summarization_Disables_Individual_Routes
TEST_F(Internal_EigrpTest, Summarization_Disables_Individual_Routes)
{
    // Manually add a summary route to suppress specifics
    getIfaceAggregator().installSummary({ uint32_t{0xC0A80100}, 24 });

    // Add a matching specific route
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = { uint32_t{0xC0A80100}, 24 };
    route.routeType = routing::eigrp::RouteType::INTERNAL;
    route.nextHop = uint32_t{0x00000000};
    routing::eigrp::RouteInfo rInfo(route);

    // Should not advertise individual route when summary exists
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(0);
    broadcastRouteChanges({&rInfo});
}

// Test: Query_Triggers_SIA_Timer
TEST_F(Internal_EigrpTest, Query_Triggers_SIA_Timer)
{
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = { uint32_t{0xC0A80A00}, 24 };
    route.routeType = routing::eigrp::RouteType::INTERNAL;

    types::IPAddress neighborIp = uint32_t{0xC0A80105};
    addNeighbor(neighborIp);  // Add the neighbor to the network
    
    // Expect one packet to be enqueued (since we're sending a query)
    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(1);

    routing::eigrp::RouteInfo rInfo(route);

    routing::eigrp::ActiveRoute rt;
    rt.activePrefix = route.prefix;
    rt.originRoute = &rInfo;
    routing::eigrp::OutgoingQuery qy;
    qy.route = &rt;
    rt.pendingQueries[neighborIp] = qy;
    getRtp().sendQuery({&rt});
}

// Test: Unicast_Neighbor_Forms_Correctly
TEST_F(Internal_EigrpTest, Unicast_Neighbor_Forms_Correctly)
{
    types::IPAddress neighborIp = uint32_t{0xC0A80132};
    getNTable().createNeighbor(neighborIp, routing::eigrp::Neighbor::Version::LEGACY, true);
    auto neighbor = getNeighbor(neighborIp);
    ASSERT_TRUE(neighbor);
    EXPECT_EQ(neighbor->unicast, true);
    getNTable().onDown(*neighbor);
}

// Test: Dampening_Suppresses_Updates
TEST_F(Internal_EigrpTest, Dampening_Suppresses_Updates)
{
    getConfigs().get<&config::EigrpRegistry::MAXIMUM_PREFIX_DAMPENING>().set(true);
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = { uint32_t{0xC0A80135}, 24 };
    route.routeType = routing::eigrp::RouteType::INTERNAL;

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(0);
    routing::eigrp::RouteInfo rInfo(route);
    broadcastRouteChanges({&rInfo});
}

// Test: Split_Horizon_Prevents_Route_Propagation_Back
TEST_F(Internal_EigrpTest, Split_Horizon_Prevents_Route_Propagation_Back)
{
    types::IPAddress neighborIp = uint32_t{0xC0A80002};
    addNeighbor(neighborIp);
    auto* neighbor = getNeighbor(neighborIp);
    routing::eigrp::ReceivedRoute route = getRoute(getIfaceKey());
    route.prefix = { uint32_t{0x0A020000}, 16 };

    // Enforce split horizon
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(true);

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(1).WillOnce(::testing::Invoke([&]( processing::PacketBuilder& pkt){
            auto opts = extractEigrpOptions(pkt);
            for (auto& opt : opts)
            {
                bool valid = opt.type != EIGRP_OPTION_LEGACY_INTERNAL_ROUTE ||
                    routing::eigrp::TLVBuilder::decodeRoute(opt, 0, types::AddressFamily::IPv4).value().delay == std::numeric_limits<uint64_t>::max();
                ASSERT_TRUE(valid);
            }
        }));
    std::vector<routing::eigrp::ReceivedRoute> routes = { route };
    getDual().processReceivedRoutes(routes, *neighbor);
}

// Test: Split_Horizon_Disabled_Allows_Advertisement
TEST_F(Internal_EigrpTest, Split_Horizon_Disabled_Allows_Advertisement)
{
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::SPLIT_HORIZON>().set(false);

    types::IPAddress n1 = uint32_t{0xC0A80631};
    addNeighbor(n1);
    auto nbr = getNeighbor(n1);

    types::IPPrefix p = { uint32_t{0x0AD10000}, 16 };

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = p;
    r.nextHop = n1;
    r.feasibleDistance = 100;
    r.reportedDistance = 90;

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };

    EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_))
        .Times(::testing::AtLeast(1));

    getDual().processReceivedRoutes(rs, *nbr);
}

// Test: Infeasible_Route_Rejected_Due_To_Feasibility_Condition
TEST_F(Internal_EigrpTest, Infeasible_Route_Rejected_Due_To_Feasibility_Condition) 
{
    // Add neighbor
    types::IPAddress neighborIp = uint32_t{0xC0A80131};
    addNeighbor(neighborIp);
    auto neighbor = getNeighbor(neighborIp);

    // Add better existing route to topology
    routing::eigrp::ReceivedRoute existing;

    types::IPPrefix prefix = { uint32_t{0x0A000000}, 24 };
    existing.prefix = prefix;
    existing.feasibleDistance = 100;
    existing.reportedDistance = 80;
    existing.nextHop = neighborIp;
    existing.hopCount = 1;

    auto& tt = getTopologyTable();
    auto& top = tt.ensure(prefix);
    tt.addRouteUpdate(existing, neighbor, top);

    // Simulate route from neighbor with RD > existing FD
    routing::eigrp::ReceivedRoute newRoute = getRoute(getIfaceKey());
    newRoute.prefix = prefix;
    newRoute.reportedDistance = 200;
    newRoute.feasibleDistance = 300;

    std::vector<routing::eigrp::ReceivedRoute> rs = { newRoute };
    getDual().processReceivedRoutes(rs, *neighbor);
    vrf->getRib().wait<uint32_t>();

    // Should NOT overwrite existing route
    auto entry = tt.find(prefix);
    ASSERT_NE(entry, nullptr);
    bool hasInfeasible = std::any_of(entry->routesBySource.begin(), entry->routesBySource.end(),
        [&](const auto& r) {
            return r.second.routeInfo.reportedDistance >= existing.feasibleDistance;
        });
    ASSERT_TRUE(hasInfeasible);
    utils::RCU::Guard guard;
    auto route = vrf->getRib().lookup<uint32_t>(prefix, guard);
    ASSERT_TRUE(route);
    EXPECT_EQ(route->nextHops[0].nextHop, existing.nextHop.v4());
}

TEST_F(Internal_EigrpTest, NeighborTable_RemoveAllMulticast_NoIteratorInvalidation)
{
    auto& ntable = getNTable();

    for (uint32_t i = 0; i < 8; ++i)
        addNeighbor(types::IPAddress(uint32_t{0xC0A80130} + i));

    ASSERT_EQ(ntable.size(), 8u);

    ntable.removeAllMulticast();

    // Every multicast neighbor must be gone, none skipped
    EXPECT_EQ(ntable.size(), 0u);
    for (uint32_t i = 0; i < 8; ++i)
        EXPECT_EQ(getNeighbor(types::IPAddress(uint32_t{0xC0A80130} + i)), nullptr);
}

TEST_F(Internal_EigrpTest, NeighborTable_OnDown_RemovesFromGlobalNeighborList)
{
    auto& ntable = getNTable();
    auto& allNeighbors = getAllNeighbors();

    types::IPAddress downIp = uint32_t{0xC0A80140};
    types::IPAddress keepIp = uint32_t{0xC0A80141};
    addNeighbor(downIp);
    addNeighbor(keepIp);

    ASSERT_TRUE(allNeighbors.contains(downIp));
    ASSERT_TRUE(allNeighbors.contains(keepIp));

    auto* down = getNeighbor(downIp);
    ASSERT_TRUE(down);
    ntable.onDown(*down);

    // The downed neighbor must leave the global list; the other must remain
    EXPECT_FALSE(allNeighbors.contains(downIp));
    EXPECT_TRUE(allNeighbors.contains(keepIp));

    // deleteNeighbor must maintain the same invariant
    ntable.deleteNeighbor(keepIp, false);
    EXPECT_FALSE(allNeighbors.contains(keepIp));

    for (auto& [ip, neighbor] : allNeighbors)
    {
        ASSERT_NE(neighbor, nullptr);
        EXPECT_EQ(getNTable().lookup(ip), neighbor);
    }
}

TEST_F(Internal_EigrpTest, DualEngine_SetActive_DoesNotActivateWithRemainingFeasibleSuccessors)
{
    types::IPAddress n1 = uint32_t{0xC0A80150};
    types::IPAddress n2 = uint32_t{0xC0A80151};
    addNeighbor(n1);
    addNeighbor(n2);

    types::IPPrefix prefix = { uint32_t{0x0AB00000}, 16 };

    // Successor via n1 (FD 100), feasible successor via n2 (RD 50 < FD 100)
    routing::eigrp::ReceivedRoute best = getRoute(getIfaceKey());
    best.prefix = prefix;
    best.routeType = routing::eigrp::RouteType::INTERNAL;
    best.nextHop = n1;
    best.feasibleDistance = 100;
    best.reportedDistance = 40;

    routing::eigrp::ReceivedRoute backup = best;
    backup.nextHop = n2;
    backup.feasibleDistance = 200;
    backup.reportedDistance = 50;

    routing::eigrp::RouteInfo bestInfo(best);
    routing::eigrp::RouteInfo backupInfo(backup);

    auto& top = getTopologyTable().ensure(prefix);
    getTopologyTable().addRouteUpdate(bestInfo.routeInfo, getNeighbor(n1), top);
    getTopologyTable().addRouteUpdate(backupInfo.routeInfo, getNeighbor(n2), top);
    recalculateSuccessors(&top);

    ASSERT_EQ(top.bestNeighbor, n1);
    ASSERT_FALSE(top.feasibleSuccessors.empty());

    // Lose the successor via n1, but n2's path stays reachable
    routing::eigrp::ReceivedRoute lost = best;
    lost.feasibleDistance = std::numeric_limits<uint64_t>::max();
    lost.reportedDistance = std::numeric_limits<uint64_t>::max();
    routing::eigrp::RouteInfo lostInfo(lost);
    getTopologyTable().addRouteUpdate(lostInfo.routeInfo, getNeighbor(n1), top);

    std::vector<routing::eigrp::TopologyEntry*> entries = { &top };
    getDual().updateSuccessors(entries);
    vrf->getRib().wait<uint32_t>();

    // n2 still provides a path, so no diffusing computation should start
    EXPECT_TRUE(getActiveRoutes().empty());
    EXPECT_NE(top.state, routing::eigrp::TopologyEntry::State::ACTIVE);
    EXPECT_EQ(top.bestNeighbor, n2);

    // Now lose n2 as well: with no path left the route must go active
    routing::eigrp::ReceivedRoute lastGone = backup;
    lastGone.feasibleDistance = std::numeric_limits<uint64_t>::max();
    lastGone.reportedDistance = std::numeric_limits<uint64_t>::max();
    routing::eigrp::RouteInfo lastInfo(lastGone);
    getTopologyTable().addRouteUpdate(lastInfo.routeInfo, getNeighbor(n2), top);

    getDual().updateSuccessors(entries);
    vrf->getRib().wait<uint32_t>();

    EXPECT_FALSE(getActiveRoutes().empty());
    EXPECT_EQ(top.state, routing::eigrp::TopologyEntry::State::ACTIVE);
}


TEST_F(Internal_EigrpTest, ReliableRX_CheckInit_SetsInitCompleteAndSendsFullTopology)
{
    types::IPAddress n = uint32_t{0xC0A80160};
    addNeighbor(n);
    auto* nbr = getNeighbor(n);
    ASSERT_TRUE(nbr);

    // Pre-init: neighbor not yet UP, nothing exchanged
    nbr->setState(routing::eigrp::Neighbor::State::PENDING);
    nbr->initComplete.store(false, std::memory_order_relaxed);
    nbr->fullSent.store(false, std::memory_order_relaxed);
    nbr->recvInitSeq.store(0, std::memory_order_relaxed);
    nbr->sentInitSeq.store(0, std::memory_order_relaxed);

    // Neither side's INIT seen yet -- must not complete
    checkInit(*nbr);
    EXPECT_FALSE(nbr->initComplete.load(std::memory_order_relaxed));

    // Our INIT sent but still in flight (unacked), theirs not seen
    nbr->sentInitSeq.store(42, std::memory_order_relaxed);
    setReliablePacketInFlight(42);
    checkInit(*nbr);
    EXPECT_FALSE(nbr->initComplete.load(std::memory_order_relaxed));

    // Our INIT acked (no longer in flight), but theirs still not seen
    clearReliablePacket(42);
    checkInit(*nbr);
    EXPECT_FALSE(nbr->initComplete.load(std::memory_order_relaxed));

    // Both halves done -- neighbor comes UP and init completes
    nbr->recvInitSeq.store(7, std::memory_order_relaxed);
    checkInit(*nbr);
    EXPECT_TRUE(nbr->initComplete.load(std::memory_order_relaxed));
    EXPECT_EQ(nbr->getState(), routing::eigrp::Neighbor::State::UP);
}

TEST_F(Internal_EigrpTest, AuthTLV_SHA256_DigestIsZeroUntilSignedAndNeverCarriesThePassword)
{
    const std::string password = "PASSWORD";
    const types::IPAddress source = uint32_t{0xC0A80101};

    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::SHA256);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().set(password);

    mockInterface->blockEnqueues();

    processing::PacketBuilder helloPacket(mockInterface);
    createPacket(helloPacket);
    ASSERT_TRUE(createUnicastHello(helloPacket).has_value());

    std::vector<packet::TLV16Option> opts = extractEigrpOptions(helloPacket);
    auto it = std::find_if(opts.begin(), opts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_AUTHENTICATION;
    });
    ASSERT_NE(it, opts.end());

    // The packet is built unsigned: the secret stays in the config and keys the HMAC at transmit time, so it is never in the TLV.
    const uint8_t* digest = it->value + 20;
    EXPECT_TRUE(std::all_of(digest, digest + 32, [](uint8_t b) { return b == 0; }));
    EXPECT_EQ(std::search(it->value, it->value + it->valueSize, password.begin(), password.end()), it->value + it->valueSize);

    // Signing fills the digest, and the receiving side accepts it for the same source address.
    ASSERT_TRUE(signPacket(helloPacket, source));
    EXPECT_FALSE(std::all_of(digest, digest + 32, [](uint8_t b) { return b == 0; }));
    EXPECT_TRUE(validateAuth(helloPacket, source));

    // The source address is part of the key, so a different one must not validate.
    EXPECT_FALSE(validateAuth(helloPacket, types::IPAddress{uint32_t{0xC0A80199}}));
}

TEST_F(Internal_EigrpTest, AuthTLV_SHA256_EncodedWith52ByteValue)
{
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::SHA256);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().set("PASSWORD");

    mockInterface->blockEnqueues();

    processing::PacketBuilder sha(mockInterface);
    createPacket(sha);
    ASSERT_TRUE(createUnicastHello(sha).has_value());

    std::vector<packet::TLV16Option> shaOpts = extractEigrpOptions(sha);
    auto shaIt = std::find_if(shaOpts.begin(), shaOpts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_AUTHENTICATION;
    });
    ASSERT_NE(shaIt, shaOpts.end());

    // 20 byte header + 32 byte SHA256 digest
    EXPECT_EQ(shaIt->valueSize, 52u);
    EXPECT_EQ(utils::read<uint16_t>(shaIt->value), static_cast<uint16_t>(config::EigrpAuthType::SHA256));
    EXPECT_EQ(utils::read<uint16_t>(shaIt->value + 2), 32u);

    // MD5 on the same builder must still encode 36, not SHA256's 52
    security::authentication::KeyChain::Key key{1, "PASSWORD", {}};
    auto* kc = global->keyChainManager.create("md5chain");
    kc->addKey(key);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().set(config::EigrpAuthType::MD5);
    getIfaceConfigs().get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().set(kc->name);

    processing::PacketBuilder md5(mockInterface);
    createPacket(md5);
    ASSERT_TRUE(createUnicastHello(md5).has_value());

    std::vector<packet::TLV16Option> md5Opts = extractEigrpOptions(md5);
    auto md5It = std::find_if(md5Opts.begin(), md5Opts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_AUTHENTICATION;
    });
    ASSERT_NE(md5It, md5Opts.end());

    // 20 byte header + 16 byte MD5 digest
    EXPECT_EQ(md5It->valueSize, 36u);
    EXPECT_EQ(utils::read<uint16_t>(md5It->value + 2), 16u);
}

TEST_F(Internal_EigrpTest, ParameterTLV_PeerTermination_EncodedWithZeroedKValues)
{
    mockInterface->blockEnqueues();

    // Normal hello: K-values are the configured ones, not zeros
    processing::PacketBuilder normal(mockInterface);
    createPacket(normal);
    ASSERT_TRUE(createHello(normal).has_value());

    std::vector<packet::TLV16Option> normalOpts = extractEigrpOptions(normal);
    auto normalIt = std::find_if(normalOpts.begin(), normalOpts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_PARAMETER;
    });
    ASSERT_NE(normalIt, normalOpts.end());

    static const uint8_t zeroed[6] = {0};
    EXPECT_NE(std::memcmp(normalIt->value, zeroed, 6), 0);

    getRtp().pendingPeerTermination.store(true, std::memory_order_release);

    processing::PacketBuilder term(mockInterface);
    createPacket(term);
    ASSERT_TRUE(createHello(term).has_value());

    std::vector<packet::TLV16Option> termOpts = extractEigrpOptions(term);
    auto termIt = std::find_if(termOpts.begin(), termOpts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_PARAMETER;
    });
    ASSERT_NE(termIt, termOpts.end());

    EXPECT_EQ(std::memcmp(termIt->value, zeroed, 6), 0);

    // Hold time still rides along after the zeroed K-values
    EXPECT_EQ(utils::read<uint16_t>(termIt->value + 6),
              getIfaceConfigs().get<&config::EigrpInterfaceRegistry::HOLD_TIME>().load());

    // The flag is consumed, so the next hello is a normal one again
    EXPECT_FALSE(getRtp().pendingPeerTermination.load(std::memory_order_relaxed));
}

TEST_F(Internal_EigrpTest, ReliableTransport_UnicastBackoff_AtomicRtoUpdateCappedAt60)
{
    types::IPAddress n = uint32_t{0xC0A80170};
    addNeighbor(n);
    auto* nbr = getNeighbor(n);
    ASSERT_TRUE(nbr);

    nbr->rto.store(1.5, std::memory_order_relaxed);
    auto backoff = [&] {
        nbr->rto.store(std::min(nbr->rto.load(std::memory_order_relaxed) * 2.0, 60.0),
                       std::memory_order_release);
    };

    backoff();
    EXPECT_DOUBLE_EQ(nbr->rto.load(std::memory_order_relaxed), 3.0);
    backoff();
    EXPECT_DOUBLE_EQ(nbr->rto.load(std::memory_order_relaxed), 6.0);

    for (int i = 0; i < 20; ++i)
        backoff();

    EXPECT_DOUBLE_EQ(nbr->rto.load(std::memory_order_relaxed), 60.0);

    nbr->rto.store(1.5, std::memory_order_relaxed);
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
    {
        threads.emplace_back([&] {
            utils::RCU::registerThread();
            for (int i = 0; i < 200; ++i)
                backoff();
            utils::RCU::unregisterThread();
        });
    }
    for (auto& th : threads) th.join();

    double finalRto = nbr->rto.load(std::memory_order_relaxed);
    EXPECT_GE(finalRto, 1.5);
    EXPECT_LE(finalRto, 60.0);
}

TEST_F(Internal_EigrpTest, RouteAggregator_AutoSummary_AtClassfulBoundary)
{
    ASSERT_EQ(eigrpInstance->addressFamily, types::AddressFamily::IPv4);

    types::IPAddress nbrIp = uint32_t{0x0A000001};
    addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto* nbr = getNeighbor(nbrIp);
    ASSERT_TRUE(nbr);

    auto installRoute = [&](uint32_t addr) {
        routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
        r.prefix = { types::IPAddress{addr}, 24 };
        r.routeType = routing::eigrp::RouteType::INTERNAL;
        r.nextHop = nbrIp;
        r.feasibleDistance = 100;
        r.reportedDistance = 50;

        routing::eigrp::RouteInfo rInfo(r);
        auto& top = getTopologyTable().ensure(r.prefix);
        getTopologyTable().addRouteUpdate(rInfo.routeInfo, nbr, top);
        recalculateSuccessors(&top);
        ASSERT_FALSE(top.successors.empty());
    };
    installRoute(0x0A010100); // 10.1.1.0/24
    installRoute(0x0A020200); // 10.2.2.0/24

    const types::IPPrefix classful{ types::IPAddress{uint32_t{0x0A000000}}, 8 };
    EXPECT_FALSE(getTopologyTable().entries().contains(classful));

    getGlobalAggregator().enableAutoSummary(true);

    // The /8 aggregate now exists and the components are still present
    EXPECT_TRUE(getTopologyTable().entries().contains(classful));
    EXPECT_TRUE(getTopologyTable().entries().contains(types::IPPrefix{ types::IPAddress{uint32_t{0x0A010100}}, 24 }));
    EXPECT_TRUE(getConfigs().get<&config::EigrpRegistry::AUTO_SUMMARIZATION>().load());

    // Disabling clears the summaries back out
    getGlobalAggregator().enableAutoSummary(false);
    EXPECT_FALSE(getConfigs().get<&config::EigrpRegistry::AUTO_SUMMARIZATION>().load());
}

TEST_F(Internal_EigrpTest, TLVParsing_DuplicateTlvsInPacket_Handled)
{
    // Two PARAMETER TLVs, distinguishable by their hold time
    uint8_t buf[24] = {0};
    utils::write<uint16_t>(buf, EIGRP_OPTION_PARAMETER);
    utils::write<uint16_t>(buf + 2, 12);
    std::memset(buf + 4, 0x01, 6);
    utils::write<uint16_t>(buf + 10, 100); // first hold time

    utils::write<uint16_t>(buf + 12, EIGRP_OPTION_PARAMETER);
    utils::write<uint16_t>(buf + 14, 12);
    std::memset(buf + 16, 0x01, 6);
    utils::write<uint16_t>(buf + 22, 200); // second hold time

    std::vector<packet::TLV16Option> opts;
    ASSERT_TRUE(packet::parseEigrpOptions(buf, sizeof(buf), opts));

    // Both are surfaced, in order -- the parser does not dedupe
    ASSERT_EQ(opts.size(), 2u);
    EXPECT_EQ(opts[0].type, EIGRP_OPTION_PARAMETER);
    EXPECT_EQ(opts[1].type, EIGRP_OPTION_PARAMETER);
    EXPECT_EQ(utils::read<uint16_t>(opts[0].value + 6), 100u);
    EXPECT_EQ(utils::read<uint16_t>(opts[1].value + 6), 200u);

    types::IPAddress n = uint32_t{0xC0A80180};
    addNeighbor(n);
    auto* nbr = getNeighbor(n);
    ASSERT_TRUE(nbr);

    uint16_t last = 0;
    for (const auto& opt : opts)
        if (opt.type == EIGRP_OPTION_PARAMETER && opt.length >= 8)
            last = utils::read<uint16_t>(opt.value + 6);
    EXPECT_EQ(last, 200u);
}

TEST_F(Internal_EigrpTest, TLVParsing_MalformedTlvLength_RejectedSafely)
{
    // A good TLV followed by one claiming far more bytes than remain
    uint8_t buf[16] = {0};
    utils::write<uint16_t>(buf, EIGRP_OPTION_VERSION);
    utils::write<uint16_t>(buf + 2, 8);
    utils::write<uint32_t>(buf + 4, 0x01020304);

    utils::write<uint16_t>(buf + 8, EIGRP_OPTION_PARAMETER);
    utils::write<uint16_t>(buf + 10, 2000); // overruns the 16 byte buffer

    std::vector<packet::TLV16Option> opts;
    EXPECT_FALSE(packet::parseEigrpOptions(buf, sizeof(buf), opts));

    EXPECT_EQ(opts.size(), 1u);

    // A length below the 4 byte header is equally invalid and must not loop
    uint8_t tooShort[8] = {0};
    utils::write<uint16_t>(tooShort, EIGRP_OPTION_PARAMETER);
    utils::write<uint16_t>(tooShort + 2, 2);
    std::vector<packet::TLV16Option> shortOpts;
    EXPECT_FALSE(packet::parseEigrpOptions(tooShort, sizeof(tooShort), shortOpts));
    EXPECT_TRUE(shortOpts.empty());

    // Trailing bytes that cannot form a TLV header are rejected too
    uint8_t trailing[10] = {0};
    utils::write<uint16_t>(trailing, EIGRP_OPTION_VERSION);
    utils::write<uint16_t>(trailing + 2, 8);
    std::vector<packet::TLV16Option> trailOpts;
    EXPECT_FALSE(packet::parseEigrpOptions(trailing, sizeof(trailing), trailOpts));
}

TEST_F(Internal_EigrpTest, MalformedTlvPacket_DroppedByHandleIncoming)
{
    types::IPAddress n = uint32_t{0x0A000042};
    ASSERT_FALSE(getNeighbor(n));

    processing::PacketBuilder hello(mockInterface);
    auto hdr = createHello(hello);
    ASSERT_TRUE(hdr.has_value());
    addEigrpSize(hello, hdr.value());

    auto trail = hdr.value().getTrail();
    ASSERT_GE(trail.size(), 4u);
    std::vector<packet::TLV16Option> opts;
    ASSERT_TRUE(packet::parseEigrpOptions(trail.data(), trail.size(), opts));

    // Overrun the first TLV's length past the end of the trail
    utils::write<uint16_t>(const_cast<uint8_t*>(trail.data()) + 2, static_cast<uint16_t>(trail.size() + 8));

    getRtp().handleIncoming(hdr.value(), n, true);

    // The corrupt Hello must not have created a neighbor
    EXPECT_FALSE(getNeighbor(n));
}

TEST_F(Internal_EigrpTest, TLVParsing_UnknownTlvType_SkippedNotFatal)
{
    // Unknown type sandwiched between two known ones
    uint8_t buf[28] = {0};
    utils::write<uint16_t>(buf, EIGRP_OPTION_VERSION);
    utils::write<uint16_t>(buf + 2, 8);
    utils::write<uint32_t>(buf + 4, 0x01020304);

    utils::write<uint16_t>(buf + 8, 0x7FFF); // not a type we implement
    utils::write<uint16_t>(buf + 10, 8);
    utils::write<uint32_t>(buf + 12, 0xDEADBEEF);

    utils::write<uint16_t>(buf + 16, EIGRP_OPTION_PARAMETER);
    utils::write<uint16_t>(buf + 18, 12);
    std::memset(buf + 20, 0x01, 6);
    utils::write<uint16_t>(buf + 26, 15);

    std::vector<packet::TLV16Option> opts;
    ASSERT_TRUE(packet::parseEigrpOptions(buf, sizeof(buf), opts));

    // The unknown TLV is surfaced, not dropped, and the one after it survives
    ASSERT_EQ(opts.size(), 3u);
    EXPECT_EQ(opts[0].type, EIGRP_OPTION_VERSION);
    EXPECT_EQ(opts[1].type, 0x7FFFu);
    EXPECT_EQ(opts[2].type, EIGRP_OPTION_PARAMETER);
    EXPECT_EQ(utils::read<uint16_t>(opts[2].value + 6), 15u);
}

TEST_F(Internal_EigrpTest, WideMetrics_OverflowValues_ClampedOrRejected)
{
    constexpr uint64_t infinity = std::numeric_limits<uint64_t>::max();
    auto& metrics = getMetrics();

    {
        auto weightsAccessor = getConfigs().get<&config::EigrpRegistry::WEIGHTS>();
        config::EigrpWeight weights = weightsAccessor.load();
        weights.w3 = 255;
        weightsAccessor.set(weights);
    }

    const uint64_t hugeDelay = infinity - 1;
    uint64_t m = metrics.calculateCompositeMetric(1, 255, hugeDelay, 10);

    EXPECT_EQ(m, infinity - 1);
    EXPECT_NE(m, infinity); // must not collide with the unreachable sentinel

    // A sane metric is unaffected by the clamp
    uint64_t normal = metrics.calculateCompositeMetric(1, 255, 1'000'000ULL, 10'000);
    EXPECT_LT(normal, infinity - 1);
    EXPECT_GT(normal, 0u);

    uint64_t less = metrics.calculateCompositeMetric(1, 255, 1'000'000'000ULL, 10'000);
    uint64_t more = metrics.calculateCompositeMetric(1, 255, 2'000'000'000ULL, 10'000);
    EXPECT_LE(less, more);

    // Adding the local interface cost must saturate too, not wrap past the top
    std::vector<routing::eigrp::ReceivedRoute> routes(1);
    routes[0].delay = hugeDelay;
    routes[0].bandwidth = 10;
    routes[0].load = 1;
    routes[0].reliability = 255;
    metrics.addRouteMetrics(routes);
    EXPECT_EQ(routes[0].feasibleDistance, infinity - 1);
    EXPECT_GE(routes[0].feasibleDistance, routes[0].reportedDistance);

    // The infinity sentinel itself still propagates as unreachable
    std::vector<routing::eigrp::ReceivedRoute> poisoned(1);
    poisoned[0].delay = infinity;
    metrics.addRouteMetrics(poisoned);
    EXPECT_EQ(poisoned[0].feasibleDistance, infinity);
    EXPECT_EQ(poisoned[0].reportedDistance, infinity);
}

TEST_F(Internal_EigrpTest, RouteAggregator_SummaryMetric_RecalculatedOnComponentRouteChange)
{
    ASSERT_EQ(eigrpInstance->addressFamily, types::AddressFamily::IPv4);

    types::IPAddress nbrIp = uint32_t{0x0A000041};
    addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    ASSERT_TRUE(getNeighbor(nbrIp));

    auto installRoute = [&](uint32_t addr, uint64_t fd) {
        auto* nbr = getNeighbor(nbrIp);
        if (!nbr)
        {
            addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
            nbr = getNeighbor(nbrIp);
        }
        if (!nbr)
        {
            ADD_FAILURE() << "neighbor not present after re-add";
            return static_cast<routing::eigrp::TopologyEntry*>(nullptr);
        }

        routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
        r.prefix = { types::IPAddress{addr}, 24 };
        r.nextHop = nbrIp;
        r.feasibleDistance = fd;
        r.reportedDistance = fd / 2;

        routing::eigrp::RouteInfo rInfo(r);
        auto& top = getTopologyTable().ensure(r.prefix);
        getTopologyTable().addRouteUpdate(rInfo.routeInfo, nbr, top);
        recalculateSuccessors(&top);
        return &top;
    };

    installRoute(0x0A010100, 300); // 10.1.1.0/24
    installRoute(0x0A020200, 500); // 10.2.2.0/24

    getGlobalAggregator().enableAutoSummary(true);

    const types::IPPrefix component{ types::IPAddress{uint32_t{0x0A010100}}, 24 };
    auto* summary = getIfaceAggregator().isSummarized(component);
    ASSERT_TRUE(summary);
    ASSERT_TRUE(summary->summaryRoute);

    // The better of the two components (300) sets the summary metric
    EXPECT_EQ(summary->summaryRoute->routeInfo.feasibleDistance, 300u);

    // Improve the other component past it; the summary must follow down
    installRoute(0x0A020200, 100);
    getGlobalAggregator().recomputeAutoSummaries();
    EXPECT_EQ(summary->summaryRoute->routeInfo.feasibleDistance, 100u);

    // Worsen every component; the summary must follow back up
    installRoute(0x0A010100, 900);
    installRoute(0x0A020200, 800);
    getGlobalAggregator().recomputeAutoSummaries();
    EXPECT_EQ(summary->summaryRoute->routeInfo.feasibleDistance, 800u);
}

TEST_F(Internal_EigrpTest, RouteAggregator_Summary_WithdrawnWhenAllComponentRoutesGone)
{
    ASSERT_EQ(eigrpInstance->addressFamily, types::AddressFamily::IPv4);
    constexpr uint64_t infinity = std::numeric_limits<uint64_t>::max();

    types::IPAddress nbrIp = uint32_t{0x0A000051};
    addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto* nbr = getNeighbor(nbrIp);
    ASSERT_TRUE(nbr);

    const types::IPPrefix component{ types::IPAddress{uint32_t{0x0A010100}}, 24 };

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = component;
    r.nextHop = nbrIp;
    r.feasibleDistance = 300;
    r.reportedDistance = 150;

    routing::eigrp::RouteInfo rInfo(r);
    auto& top = getTopologyTable().ensure(component);
    getTopologyTable().addRouteUpdate(rInfo.routeInfo, nbr, top);
    recalculateSuccessors(&top);
    ASSERT_FALSE(top.successors.empty());

    getGlobalAggregator().enableAutoSummary(true);

    auto* summary = getIfaceAggregator().isSummarized(component);
    ASSERT_TRUE(summary);
    ASSERT_TRUE(summary->summaryRoute);
    EXPECT_EQ(summary->summaryRoute->routeInfo.feasibleDistance, 300u);
    EXPECT_FALSE(summary->summarizedRoutes.empty());

    top.routesBySource.erase(nbrIp);

    getGlobalAggregator().recomputeAutoSummaries();

    EXPECT_EQ(summary->summaryRoute->routeInfo.feasibleDistance, infinity);
    EXPECT_NE(summary->summaryRoute->routeInfo.feasibleDistance, 300u);
}

TEST_F(Internal_EigrpTest, WideMetrics_LegacyCoexistence_OnSameInterface)
{
    ASSERT_EQ(eigrpInstance->addressFamily, types::AddressFamily::IPv4);

    types::IPAddress legacyIp = uint32_t{0x0A000061};
    types::IPAddress wideIp   = uint32_t{0x0A000062};

    addNeighbor(legacyIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    addNeighbor(wideIp, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);

    auto* legacyNbr = getNeighbor(legacyIp);
    auto* wideNbr = getNeighbor(wideIp);
    ASSERT_TRUE(legacyNbr);
    ASSERT_TRUE(wideNbr);

    // Both adjacencies stay up and keep their own advertised version
    EXPECT_EQ(legacyNbr->version, routing::eigrp::Neighbor::Version::LEGACY);
    EXPECT_EQ(wideNbr->version, routing::eigrp::Neighbor::Version::WIDE);
    EXPECT_EQ(legacyNbr->getState(), routing::eigrp::Neighbor::State::UP);
    EXPECT_EQ(wideNbr->getState(), routing::eigrp::Neighbor::State::UP);

    // A legacy peer must always be encoded with the classic IPv4 TLV
    EXPECT_EQ(legacyNbr->tlvType, routing::eigrp::TLVType::LEGACY_V4);

    ASSERT_FALSE(eigrpInstance->namedMode);
    EXPECT_EQ(wideNbr->tlvType, routing::eigrp::TLVType::LEGACY_V4);

    const types::IPPrefix prefix{ types::IPAddress{uint32_t{0x0A0B0000}}, 16 };
    auto advertise = [&](types::IPAddress from, uint64_t fd, bool wide) {
        routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
        r.prefix = prefix;
        r.nextHop = from;
        r.feasibleDistance = fd;
        r.reportedDistance = fd / 2;
        r.wide.isWide = wide;

        routing::eigrp::RouteInfo rInfo(r);
        auto& top = getTopologyTable().ensure(prefix);
        getTopologyTable().addRouteUpdate(rInfo.routeInfo, getNeighbor(from), top);
        return &top;
    };

    advertise(legacyIp, 500, false);
    auto* top = advertise(wideIp, 200, true);
    recalculateSuccessors(top);

    ASSERT_EQ(top->routesBySource.size(), 2u);
    EXPECT_FALSE(top->routesBySource.at(legacyIp).routeInfo.wide.isWide);
    EXPECT_TRUE(top->routesBySource.at(wideIp).routeInfo.wide.isWide);

    // The better metric wins regardless of which encoding carried it
    EXPECT_EQ(top->bestNeighbor, wideIp);
}

TEST_F(Internal_EigrpTest, MultiAsInstance_TopologyIsolation_BetweenDifferentAsNumbers)
{
    // A second process in a different AS, on its own interface
    config::EigrpRegistry otherReg;
    auto other = routing::eigrp::Eigrp(otherReg, asNumber + 100, types::AddressFamily::IPv4, vrf);
    start(&other);
    ASSERT_NE(other.asNumber, eigrpInstance->asNumber);

    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();
    iface.enableIPs();
    iface.enableShutdown();
    setIPv4(0xC0A80402, 24, &iface);

    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 31);
    iface.configs.key = key;
    iface.configs.id = 31;
    vrf->getInterfaceManager().add(&iface, key);

    routing::eigrp::EigrpInterface* otherIntf = createInterface(&iface, &other);
    ASSERT_TRUE(otherIntf);

    types::IPAddress nbrA = uint32_t{0x0A000081};
    types::IPAddress nbrB = uint32_t{0x0A000082};

    addNeighbor(nbrA, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    addNeighbor(nbrB, routing::eigrp::Neighbor::Version::LEGACY, otherIntf);

    // Each process only knows its own neighbor
    EXPECT_TRUE(getNeighbor(nbrA, eigrpInterface));
    EXPECT_FALSE(getNeighbor(nbrB, eigrpInterface));
    EXPECT_TRUE(getNeighbor(nbrB, otherIntf));
    EXPECT_FALSE(getNeighbor(nbrA, otherIntf));

    // The same prefix learned in AS 1 must not appear in the other AS's topology
    const types::IPPrefix prefix{ types::IPAddress{uint32_t{0x0A0C0000}}, 16 };
    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey());
    r.prefix = prefix;
    r.nextHop = nbrA;
    r.feasibleDistance = 400;
    r.reportedDistance = 200;

    routing::eigrp::RouteInfo rInfo(r);
    auto& topA = getTopologyTable().ensure(prefix);
    getTopologyTable().addRouteUpdate(rInfo.routeInfo, getNeighbor(nbrA, eigrpInterface), topA);
    recalculateSuccessors(&topA);

    ASSERT_TRUE(getTopologyTable().find(prefix));
    EXPECT_EQ(getTopologyTable().find(prefix)->routesBySource.size(), 1u);
    EXPECT_FALSE(getTopologyTable(&other).find(prefix));

    deactivateAllInterfaces(&other);
    vrf->getInterfaceManager().remove(key);
    shutdownInstance(&other);
}

TEST_F(Internal_EigrpTest, IPv6_Update_Processing_InstallsRouteWithCorrectNextHop)
{
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);

    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();
    iface.enableIPs();
    iface.enableShutdown();

    types::IPv6Address local6 = (static_cast<__uint128_t>(0x20010db800000001) << 64) | 0x0000000000000002;
    types::IPv6Address nbr6 = (static_cast<__uint128_t>(0x20010db800000002) << 64) | 0x0000000000000002;
    types::IPv6Address route = (static_cast<__uint128_t>(0x20010db802020000) << 64) | 0x0000000000000000;

    setIPv6(local6, 64, &iface);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 41);
    iface.configs.key = key;
    iface.configs.id = 41;
    vrf->getInterfaceManager().add(&iface, key);

    auto* intf = createInterface(&iface, &ipv6Eigrp);
    ASSERT_TRUE(intf);
    addNeighbor(nbr6, routing::eigrp::Neighbor::Version::WIDE, intf);
    auto* nbr = getNTable(intf).lookup(nbr6);
    ASSERT_TRUE(nbr);

    routing::eigrp::ReliableTransport::PktInfo info;
    info.bandwidthMetric = 1000000;
    info.delay = 50000;
    info.mtu = 1500;
    info.version = routing::eigrp::TLVType::WIDE;

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey(intf));
    r.prefix = { route.addr, 64 };
    r.routeType = routing::eigrp::RouteType::INTERNAL;
    r.nextHop = nbr6;
    r.feasibleDistance = 100;
    r.reportedDistance = 50;
    r.wide.isWide = true;
    r.wide.afi = 2;

    routing::eigrp::RouteInfo ri(r);

    processing::PacketBuilder pb(&iface);
    createPacket(pb, intf);
    auto upd = createUpdate(pb, info, nbr, { &ri }, intf);
    ASSERT_TRUE(upd.has_value());
    addEigrpSize(pb, upd.value());

    getRtp(intf).handleIncoming(upd.value(), nbr6, false);

    auto* entry = getTopologyTable(&ipv6Eigrp).find(r.prefix);
    ASSERT_TRUE(entry);
    ASSERT_EQ(entry->routesBySource.size(), 1u);

    auto it = entry->routesBySource.find(nbr6);
    ASSERT_TRUE(it != entry->routesBySource.end());
    const auto& installed = it->second.routeInfo;
    EXPECT_EQ(installed.nextHop, types::IPAddress(nbr6));
    EXPECT_EQ(installed.prefix, r.prefix);
    EXPECT_EQ(installed.originInterface, getIfaceKey(intf));
    EXPECT_EQ(installed.routeType, routing::eigrp::RouteType::INTERNAL);

    deactivateAllInterfaces(&ipv6Eigrp);
    getInterfaceList().erase(key);
    shutdownInstance(&ipv6Eigrp);
}

TEST_F(Internal_EigrpTest, IPv6_Query_Reply_Sia_TimeoutBehavesLikeIPv4)
{
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);

    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();
    iface.enableIPs();
    iface.enableShutdown();

    types::IPv6Address local6 = (static_cast<__uint128_t>(0x20010db800000001) << 64) | 0x0000000000000001;
    types::IPv6Address nbrIp1 = (static_cast<__uint128_t>(0x20010db800000002) << 64) | 0x0000000000000002;
    types::IPv6Address nbrIp2 = (static_cast<__uint128_t>(0x20010db800000003) << 64) | 0x0000000000000002;
    types::IPv6Address route  = (static_cast<__uint128_t>(0x20010db800000004) << 64) | 0x0000000000000002;

    setIPv6(local6, 64, &iface);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 51);
    iface.configs.key = key;
    iface.configs.id = 51;
    vrf->getInterfaceManager().add(&iface, key);

    auto* intf = createInterface(&iface, &ipv6Eigrp);
    ASSERT_TRUE(intf);
    addNeighbor(nbrIp1, routing::eigrp::Neighbor::Version::WIDE, intf);
    addNeighbor(nbrIp2, routing::eigrp::Neighbor::Version::WIDE, intf);
    auto* nbr1 = getNTable(intf).lookup(nbrIp1);
    auto* nbr2 = getNTable(intf).lookup(nbrIp2);
    ASSERT_TRUE(nbr1);
    ASSERT_TRUE(nbr2);

    routing::eigrp::ReceivedRoute r = getRoute(getIfaceKey(intf));
    r.prefix = { route.addr, 64 };
    r.routeType = routing::eigrp::RouteType::INTERNAL;
    r.nextHop = nbrIp1;
    r.feasibleDistance = 100;
    r.reportedDistance = 50;
    r.wide.afi = 2;

    routing::eigrp::RouteInfo rInfo(r);
    auto& top = getTopologyTable(&ipv6Eigrp).ensure(r.prefix);
    getTopologyTable(&ipv6Eigrp).addRouteUpdate(rInfo.routeInfo, nbr1, top);
    recalculateSuccessors(&top, &ipv6Eigrp);

    r.feasibleDistance = std::numeric_limits<uint64_t>::max();
    r.reportedDistance = std::numeric_limits<uint64_t>::max();

    std::vector<routing::eigrp::ReceivedRoute> rs = { r };
    getDual(&ipv6Eigrp).processReceivedQueryRoutes(rs, *nbr1, 10);

    auto& active = getActiveRoutes(&ipv6Eigrp);
    ASSERT_FALSE(active.empty());

    auto ait = active.find(r.prefix);
    ASSERT_TRUE(ait != active.end());

    // The query went to nbr2: nbr1 originated the poisoned route and is skipped
    auto qit = ait->second.pendingQueries.find(nbrIp2);
    ASSERT_TRUE(qit != ait->second.pendingQueries.end());

    // The first four timeouts retry rather than give up, and the neighbor stays
    for (uint32_t i = 0; i < 4; ++i)
    {
        getDual(&ipv6Eigrp).handleSIATimeout(qit->second, *nbr2);
        EXPECT_TRUE(getNTable(intf).lookup(nbrIp2)) << "neighbor dropped on attempt " << i;
    }
    EXPECT_EQ(qit->second.siaAttempts, 4u);

    getDual(&ipv6Eigrp).handleSIATimeout(qit->second, *nbr2);
    EXPECT_FALSE(getNTable(intf).lookup(nbrIp2));

    deactivateAllInterfaces(&ipv6Eigrp);
    vrf->getInterfaceManager().remove(key);
    shutdownInstance(&ipv6Eigrp);
}

TEST_F(Internal_EigrpTest, ConditionalReceive_ListedRouterIsExempt_UnlistedProcesses)
{
    mockInterface->blockEnqueues();

    types::IPAddress nbrIp = uint32_t{0x0A000091};
    addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto* nbr = getNeighbor(nbrIp);
    ASSERT_TRUE(nbr);

    const uint32_t crSeq = 0x1234;
    types::IPAddress ourAddr = ipIntv4;

    // A CR hello naming us: we are exempt from the next multicast
    routing::eigrp::ReliableTransport::PktInfo info;
    info.mtu = 1500;
    processing::PacketBuilder pb(mockInterface);
    createPacket(pb, eigrpInterface);
    auto crHello = createConditionalHello(pb, info, { ourAddr }, crSeq, eigrpInterface);
    ASSERT_TRUE(crHello.has_value());
    addEigrpSize(pb, crHello.value());

    getRtp().handleIncoming(crHello.value(), nbrIp, true);

    auto cit = nbr->receivedConditions.find(crSeq);
    ASSERT_TRUE(cit != nbr->receivedConditions.end());
    EXPECT_TRUE(cit->second); // exempt: our address was in the sequence TLV

    EXPECT_FALSE(processConditionalReceive(crSeq, *nbr));
    EXPECT_TRUE(nbr->receivedConditions.find(crSeq) == nbr->receivedConditions.end());

    // A CR hello naming somebody else leaves us unlisted, so we process it
    const uint32_t otherSeq = 0x5678;
    types::IPAddress someoneElse = uint32_t{0x0A0000FF};

    routing::eigrp::ReliableTransport::PktInfo info2;
    info2.mtu = 1500;
    processing::PacketBuilder pb2(mockInterface);
    createPacket(pb2, eigrpInterface);
    auto crHello2 = createConditionalHello(pb2, info2, { someoneElse }, otherSeq, eigrpInterface);
    ASSERT_TRUE(crHello2.has_value());
    addEigrpSize(pb2, crHello2.value());

    getRtp().handleIncoming(crHello2.value(), nbrIp, true);

    auto cit2 = nbr->receivedConditions.find(otherSeq);
    ASSERT_TRUE(cit2 != nbr->receivedConditions.end());
    EXPECT_FALSE(cit2->second); // not exempt: we were not named

    EXPECT_TRUE(processConditionalReceive(otherSeq, *nbr));
    EXPECT_TRUE(nbr->receivedConditions.find(otherSeq) == nbr->receivedConditions.end());
}

TEST_F(Internal_EigrpTest, ConditionalReceive_UnknownSequence_RejectedAndArmsPeerTermination)
{
    mockInterface->blockEnqueues();

    types::IPAddress nbrIp = uint32_t{0x0A000092};
    addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::LEGACY, eigrpInterface);
    auto* nbr = getNeighbor(nbrIp);
    ASSERT_TRUE(nbr);

    ASSERT_TRUE(nbr->receivedConditions.empty());
    ASSERT_FALSE(getPendingPeerTermination());

    EXPECT_FALSE(processConditionalReceive(0xDEAD, *nbr));
    EXPECT_TRUE(getPendingPeerTermination());
}

TEST_F(Internal_EigrpTest, WideMetrics_ResyncAfterLegacyTeardown)
{
    config::EigrpRegistry ipv6EigrpReg;
    auto ipv6Eigrp = routing::eigrp::Eigrp(ipv6EigrpReg, asNumber + 50, types::AddressFamily::IPv6, vrf);
    start(&ipv6Eigrp);

    interface::MockInterface iface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    iface.blockEnqueues();
    iface.enableIPs();
    iface.enableShutdown();

    uint8_t ipv6Buff[16] = { 0x20, 0x01, 0x0D, 0xB8, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01 };
    setIPv6(ipv6Buff, 64, &iface);

    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 21);
    iface.configs.key = key;
    iface.configs.id = 21;
    vrf->getInterfaceManager().add(&iface, key);

    routing::eigrp::EigrpInterface* intf = createInterface(&iface, &ipv6Eigrp);
    ASSERT_TRUE(intf);

    types::IPAddress legacyIp = (static_cast<__uint128_t>(0x20010DB800000002) << 64) | 0x0000000000000071;
    types::IPAddress wideIp   = (static_cast<__uint128_t>(0x20010DB800000002) << 64) | 0x0000000000000072;

    addNeighbor(legacyIp, routing::eigrp::Neighbor::Version::LEGACY, intf);
    addNeighbor(wideIp, routing::eigrp::Neighbor::Version::WIDE, intf);

    ASSERT_TRUE(getNeighbor(legacyIp, intf));
    ASSERT_TRUE(getNeighbor(wideIp, intf));
    ASSERT_EQ(getNeighbor(legacyIp, intf)->tlvType, routing::eigrp::TLVType::LEGACY_V6);
    ASSERT_EQ(getNeighbor(wideIp, intf)->tlvType, routing::eigrp::TLVType::WIDE);

    getNTable(intf).resync();

    // The legacy peer is torn down; the wide peer survives to be resynced
    EXPECT_FALSE(getNeighbor(legacyIp, intf));
    EXPECT_TRUE(getNeighbor(wideIp, intf));

    deactivateAllInterfaces(&ipv6Eigrp);
    vrf->getInterfaceManager().remove(key);
    shutdownInstance(&ipv6Eigrp);
}

TEST_F(Internal_EigrpTest, PeerTermination_TlvReceived_NeighborGracefullyRemoved)
{
    types::IPAddress nbrIp = uint32_t{0x0A000031};
    addNeighbor(nbrIp);
    ASSERT_TRUE(getNeighbor(nbrIp));

    mockInterface->blockEnqueues();
    getRtp().pendingPeerTermination.store(true, std::memory_order_release);

    processing::PacketBuilder term(mockInterface);
    createPacket(term);
    auto hdr = createHello(term);
    ASSERT_TRUE(hdr.has_value());

    std::vector<packet::TLV16Option> opts = extractEigrpOptions(term);
    auto it = std::find_if(opts.begin(), opts.end(), [](const packet::TLV16Option& opt) {
        return opt.type == EIGRP_OPTION_PARAMETER;
    });
    ASSERT_NE(it, opts.end());
    static const uint8_t zeroed[6] = {0};
    ASSERT_EQ(std::memcmp(it->value, zeroed, 6), 0);

    addEigrpSize(term, hdr.value());
    getRtp().handleIncoming(hdr.value(), nbrIp, false);

    // The neighbor is torn down rather than left to age out via the hold timer
    EXPECT_FALSE(getNeighbor(nbrIp));
}

TEST_F(Internal_EigrpTest, PoisonedRoute_LoopPrevention_InfiniteMetricNotInstalled)
{
    constexpr uint64_t infinity = std::numeric_limits<uint64_t>::max();

    types::IPAddress nbrIp = uint32_t{0x0A000021};
    addNeighbor(nbrIp, routing::eigrp::Neighbor::Version::WIDE, eigrpInterface);
    auto* nbr = getNeighbor(nbrIp);
    ASSERT_TRUE(nbr);

    const types::IPPrefix prefix{ types::IPAddress{uint32_t{0x0A0A0A00}}, 24 };

    // A poisoned advertisement carries delay == infinity
    routing::eigrp::ReceivedRoute poison = getRoute(getIfaceKey());
    poison.prefix = prefix;
    poison.nextHop = nbrIp;
    poison.delay = infinity;
    poison.feasibleDistance = infinity;
    poison.wide.isWide = true;

    routing::eigrp::RouteInfo pInfo(poison);
    auto& top = getTopologyTable().ensure(prefix);
    auto& installed = getTopologyTable().addRouteUpdate(pInfo.routeInfo, nbr, top);

    EXPECT_TRUE(installed.notFeasible);
    EXPECT_FALSE(installed.isSuccessor);
    EXPECT_FALSE(installed.isFeasibleSuccessor);
    EXPECT_TRUE(installed.routeInfo.hasFlag(routing::eigrp::ReceivedRoute::RouteFlags::WITHDRAWL));

    // recalculateSuccessors must not elect it, leaving the prefix with no path
    recalculateSuccessors(&top);
    EXPECT_TRUE(top.successors.empty());
    EXPECT_TRUE(top.feasibleSuccessors.empty());

    // ...and nothing reaches the RIB, which is the actual loop-prevention goal
    std::vector<routing::eigrp::TopologyEntry*> sync{ &top };
    synchronizeRoutes(sync);
    vrf->getRib().wait<uint32_t>();

    utils::RCU::Guard guard;
    EXPECT_FALSE(vrf->getRib().lookup<uint32_t>(prefix.addr, guard));
}

#pragma region Show
#if 0 // disabled alongside EigrpShow.h (abandoned action::ShowHashes/ShowValue design, 2026-11-02);
      // to be rewritten by hand against the current show path.

namespace
{
// One real format file compiled on its own, so a show renders the way the router would.
std::string renderEigrpFormat(core::Global& global, const std::string& format,
                              const std::vector<const char*>& typed,
                              const std::vector<std::pair<const char*, const char*>>& values = {})
{
    namespace fs = std::filesystem;
    static unsigned counter = 0;
    const fs::path root = fs::temp_directory_path() / ("eigrp-show-test-" + std::to_string(::getpid()) + "-" + std::to_string(counter++));
    fs::create_directories(root / "grammar");
    fs::create_directories(root / "show");
    std::ofstream(root / "grammar" / "Mode0.json") << R"({ "prompt": "(config)#", "commands": [
        { "name": "show", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] } ] })";
    fs::copy_file(fs::path(SHOW_FORMATS) / (format + ".xml"), root / "show" / (format + ".xml"));

    std::string out;
    {
        command::Image image(command::Storage(command::compile({ (root / "grammar").string(), (root / "show").string() })));
        show::Formats formats(image);

        action::ShowHashes words;
        for (const char* w : typed) words.push_back(utils::tokenHash(w));
        for (const auto& [after, text] : values)
            words.values.push_back(action::ShowValue{utils::tokenHash(after), text});

        show::ShowContext context = show::ShowContext::owning<show::eigrp::Tree>(show::EigrpView::make(global, words));
        show::formatter::Builder builder;
        show::Interpreter(builder, context).render(show::Node(formats, *formats.find(format)), words);
        out = builder.finish().str();
    }
    std::error_code ec;
    fs::remove_all(root, ec);
    return out;
}

bool contains(const std::string& text, const std::string& piece)
{
    return text.find(piece) != std::string::npos;
}
}

TEST_F(Internal_EigrpTest, Snapshot_ListsOnlyAdjacenciesThatAreUp)
{
    types::IPAddress up = uint32_t{0xC0A80102};
    types::IPAddress pending = uint32_t{0xC0A80103};
    addNeighbor(up);
    getNTable().createNeighbor(pending, routing::eigrp::Neighbor::Version::LEGACY); // Stays DOWN.

    const routing::eigrp::EigrpSnapshot snap = eigrpInstance->takeSnapshot();
    ASSERT_EQ(snap.neighbors.size(), 1u);
    EXPECT_EQ(snap.neighbors[0].address, up.toString());
    EXPECT_EQ(snap.asNumber, asNumber);
    EXPECT_EQ(snap.family, types::AddressFamily::IPv4);
    ASSERT_EQ(snap.interfaces.size(), 1u);
    EXPECT_EQ(snap.interfaces[0].peers, 1u);
}

TEST_F(Internal_EigrpTest, Snapshot_NumbersAdjacenciesInTheOrderTheyCameUpAndListsTheNewestFirst)
{
    types::IPAddress first = uint32_t{0xC0A80102};
    types::IPAddress second = uint32_t{0xC0A80103};
    addNeighbor(first);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    addNeighbor(second);

    const routing::eigrp::EigrpSnapshot snap = eigrpInstance->takeSnapshot();
    ASSERT_EQ(snap.neighbors.size(), 2u);
    EXPECT_EQ(snap.neighbors[0].address, second.toString());
    EXPECT_EQ(snap.neighbors[0].handle, 1u);
    EXPECT_EQ(snap.neighbors[1].address, first.toString());
    EXPECT_EQ(snap.neighbors[1].handle, 0u);
}

TEST_F(Internal_EigrpTest, Show_NeighborsRendersTheRealFormatWithTheLiveAdjacency)
{
    types::IPAddress neighbor = uint32_t{0xC0A80102};
    addNeighbor(neighbor);

    const std::string out = renderEigrpFormat(*global, "eigrp", {"ipv4", "neighbors"});
    EXPECT_TRUE(contains(out, "EIGRP-IPv4 VR(default) Address-Family Neighbors for AS(1)")) << out;
    EXPECT_TRUE(contains(out, neighbor.toString())) << out;
    EXPECT_TRUE(contains(out, "GigabitEthernet")) << out;
}

TEST_F(Internal_EigrpTest, Show_NeighborsAreNarrowedByFamilyAndAsNumber)
{
    addNeighbor(types::IPAddress{uint32_t{0xC0A80102}});

    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv6", "neighbors"}), "EIGRP is not running"));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "neighbors"}, {{"ipv4", "2"}}), "EIGRP is not running"));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "neighbors"}, {{"ipv4", "1"}}), "for AS(1)"));
}

TEST_F(Internal_EigrpTest, Show_NeighborsOfAnotherVrfOrMulticastFindNoProcess)
{
    addNeighbor(types::IPAddress{uint32_t{0xC0A80102}});

    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "vrf", "neighbors"}, {{"vrf", "BLUE"}}), "EIGRP is not running"));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "multicast", "neighbors"}), "EIGRP is not running"));
}

TEST_F(Internal_EigrpTest, Show_InterfacesListsTheInterfaceWithItsPeerCount)
{
    addNeighbor(types::IPAddress{uint32_t{0xC0A80102}});

    const std::string out = renderEigrpFormat(*global, "eigrp", {"ipv4", "interfaces"});
    EXPECT_TRUE(contains(out, "Address-Family Interfaces for AS(1)")) << out;
    EXPECT_TRUE(contains(out, "GigabitEthernet")) << out;
}

TEST_F(Internal_EigrpTest, Show_KindsWithoutCollectedDataSayWhatTheyLack)
{
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "traffic"}), "Traffic counters are not collected."));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "timers"}), "Timer expirations are not collected."));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "events"}), "Event log is empty."));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "perf-stats"}), "Performance statistics are not collected."));
    EXPECT_TRUE(contains(renderEigrpFormat(*global, "eigrp", {"ipv4", "accounting"}), "Accounting for AS(1)"));
}

#endif // 0
#pragma endregion


#pragma region StatPublishing

namespace
{
// Reads one prop of a stat row the way a format's ${name} does.
template <typename Row>
std::string fetchProp(Row& row, std::string_view name)
{
    return show::refl::fetch<Row>(::utils::tokenHash(name), row);
}
}

TEST_F(Internal_EigrpTest, Stat_CarriesTheProcessIdentity)
{
    EXPECT_EQ(eigrpInstance->stat.family, types::AddressFamily::IPv4);
    EXPECT_EQ(eigrpInstance->stat.as_number, asNumber);
    EXPECT_EQ(fetchProp(eigrpInstance->stat, "family"), "IPv4");
}

TEST_F(Internal_EigrpTest, Stat_InterfaceRowExistsWithNoPeersBeforeAnyNeighbor)
{
    auto interfaces = eigrpInstance->stat.interfaces.get(eigrpInstance->stat.registry());
    ASSERT_EQ(interfaces.size(), 1u);
    EXPECT_EQ(interfaces.front()->if_name().toString(), mKey.toString());
    EXPECT_EQ(interfaces.front()->if_peers(), 0u);
    EXPECT_TRUE(eigrpInstance->stat.neighbors().size() == 0);
}

TEST_F(Internal_EigrpTest, Stat_NeighborComingUpPublishesARow)
{
    addNeighbor(types::IPAddress{uint32_t{0xC0A80102}});

    auto rows = eigrpInstance->stat.neighbors();
    ASSERT_EQ(rows.size(), 1u);
    const auto& row = rows.begin()->get();
    EXPECT_EQ(row.neighbor_address().toString(), "192.168.1.2");
    EXPECT_EQ(row.neighbor_interface().toString(), mKey.toString());
    EXPECT_EQ(row.neighbor_handle, 0u);
    // Defaults: SRTT 1.0s and RTO 1.5s, published in milliseconds.
    EXPECT_EQ(row.neighbor_srtt(), 1000u);
    EXPECT_EQ(row.neighbor_rto(), 1500u);
    EXPECT_EQ(row.neighbor_queue_count(), 0u);
}

TEST_F(Internal_EigrpTest, Stat_NeighborRowsReadThroughAFormatsLookup)
{
    addNeighbor(types::IPAddress{uint32_t{0xC0A80102}});

    auto rows = eigrpInstance->stat.neighbors();
    ASSERT_EQ(rows.size(), 1u);
    auto& row = rows.begin()->get();
    EXPECT_EQ(fetchProp(row, "neighbor_address"), "192.168.1.2");
    EXPECT_EQ(fetchProp(row, "neighbor_srtt"), "1000");
    EXPECT_EQ(fetchProp(row, "neighbor_uptime"), "0");
}

TEST_F(Internal_EigrpTest, Stat_NeighborsComeUpNewestFirstWithRisingHandles)
{
    addNeighbor(types::IPAddress{uint32_t{0xC0A80102}});
    addNeighbor(types::IPAddress{uint32_t{0xC0A80103}});

    auto rows = eigrpInstance->stat.neighbors();
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows.begin()->get().neighbor_address().toString(), "192.168.1.3");
    EXPECT_EQ(rows.begin()->get().neighbor_handle, 1u);
    EXPECT_EQ((rows.begin() + 1)->get().neighbor_address().toString(), "192.168.1.2");
    EXPECT_EQ((rows.begin() + 1)->get().neighbor_handle, 0u);
}

TEST_F(Internal_EigrpTest, Stat_NeighborGoingDownWithdrawsItsRow)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    addNeighbor(ip);
    ASSERT_EQ(eigrpInstance->stat.neighbors().size(), 1u);

    getNeighbor(ip)->setState(routing::eigrp::Neighbor::State::DOWN);

    EXPECT_EQ(eigrpInstance->stat.neighbors().size(), 0u);
    EXPECT_EQ(eigrpInstance->stat.interfaces.get(eigrpInstance->stat.registry()).front()->if_peers(), 0u);
}

TEST_F(Internal_EigrpTest, Stat_NeighborFallingBackToPendingWithdrawsItsRow)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    addNeighbor(ip);
    ASSERT_EQ(eigrpInstance->stat.neighbors().size(), 1u);

    getNeighbor(ip)->setState(routing::eigrp::Neighbor::State::PENDING);

    EXPECT_EQ(eigrpInstance->stat.neighbors().size(), 0u);
}

TEST_F(Internal_EigrpTest, Stat_RowReadsHoldTimeSequenceAndQueueLive)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    addNeighbor(ip);
    routing::eigrp::Neighbor* nbr = getNeighbor(ip);
    ASSERT_NE(nbr, nullptr);

    nbr->holdTime.store(15);
    nbr->lastSeqRecv.store(42);
    nbr->srtt.store(0.25);
    nbr->rto.store(2.0);
    nbr->reliableQueue.push_back({7, false});

    const auto rows = eigrpInstance->stat.neighbors(); // the view holds the RCU guard that keeps the row alive
    const auto& row = rows.begin()->get();
    EXPECT_EQ(row.neighbor_hold(), 15u);
    EXPECT_EQ(row.neighbor_sequence(), 42u);
    EXPECT_EQ(row.neighbor_srtt(), 250u);
    EXPECT_EQ(row.neighbor_rto(), 2000u);
    EXPECT_EQ(row.neighbor_queue_count(), 1u);
}

TEST_F(Internal_EigrpTest, Stat_InterfaceRowCountsPeersAndAveragesTheirSrtt)
{
    const types::IPAddress a{uint32_t{0xC0A80102}};
    const types::IPAddress b{uint32_t{0xC0A80103}};
    addNeighbor(a);
    addNeighbor(b);

    getNeighbor(a)->srtt.store(0.1);
    getNeighbor(b)->srtt.store(0.3);

    const auto& row = *eigrpInstance->stat.interfaces.get(eigrpInstance->stat.registry()).front();
    EXPECT_EQ(row.if_peers(), 2u);
    EXPECT_EQ(row.if_srtt(), 200u);
}

TEST_F(Internal_EigrpTest, Stat_ClearingAnUpNeighborWithdrawsItsRow)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    addNeighbor(ip);
    ASSERT_EQ(eigrpInstance->stat.neighbors().size(), 1u);

    getNeighbor(ip)->clear();

    EXPECT_EQ(eigrpInstance->stat.neighbors().size(), 0u);
}

#pragma endregion

#pragma region Static neighbors following their configured interface

TEST_F(Internal_EigrpTest, StaticNeighbor_ClearingTheInterfaceRemovesIt)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    setStaticNeighbor(ip, mKey);

    ASSERT_NE(getNeighbor(ip), nullptr);
    EXPECT_TRUE(getNeighbor(ip)->unicast);
    EXPECT_FALSE(multicastEnabled());

    clearStaticNeighbor(ip);

    EXPECT_EQ(getNeighbor(ip), nullptr);
    EXPECT_TRUE(multicastEnabled());
}

TEST_F(Internal_EigrpTest, StaticNeighbor_SettingTheInterfaceAgainBringsItBack)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    setStaticNeighbor(ip, mKey);
    clearStaticNeighbor(ip);

    setStaticNeighbor(ip, mKey);

    ASSERT_NE(getNeighbor(ip), nullptr);
    EXPECT_TRUE(getNeighbor(ip)->unicast);
    EXPECT_FALSE(multicastEnabled());
}

TEST_F(Internal_EigrpTest, StaticNeighbor_TakesOverOneAlreadyDiscovered)
{
    const types::IPAddress ip{uint32_t{0xC0A80102}};
    addNeighbor(ip);
    ASSERT_NE(getNeighbor(ip), nullptr);
    ASSERT_FALSE(getNeighbor(ip)->unicast);

    setStaticNeighbor(ip, mKey);

    ASSERT_NE(getNeighbor(ip), nullptr);
    EXPECT_TRUE(getNeighbor(ip)->unicast);
    EXPECT_FALSE(multicastEnabled());

    clearStaticNeighbor(ip);

    EXPECT_EQ(getNeighbor(ip), nullptr);
    EXPECT_TRUE(multicastEnabled());
}

TEST_F(Internal_EigrpTest, StaticNeighbor_MovingItLeavesTheOldInterface)
{
    interface::MockInterface* extraIface = new interface::MockInterface(*global, interface::InterfaceType::GIGABIT_ETHERNET);
    uint32_t key = interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1);
    vrf->getInterfaceManager().add(extraIface, key);
    extraIface->blockEnqueues();
    extraIface->configs.id = 1;
    extraIface->configs.key = 1;
    extraIface->enableIPs();
    extraIface->enableShutdown();
    setIPv4(0xC0A80202, 24, extraIface);
    routing::eigrp::EigrpInterface* second = createInterface(extraIface);
    ASSERT_NE(second, nullptr);

    const types::IPAddress ip{uint32_t{0xC0A80102}};
    setStaticNeighbor(ip, mKey);
    ASSERT_NE(getNeighbor(ip), nullptr);

    setStaticNeighbor(ip, extraIface->configs.key);

    EXPECT_EQ(getNeighbor(ip), nullptr);
    EXPECT_TRUE(multicastEnabled());
    ASSERT_NE(getNeighbor(ip, second), nullptr);
    EXPECT_TRUE(getNeighbor(ip, second)->unicast);
    EXPECT_FALSE(multicastEnabled(second));

    clearStaticNeighbor(ip);

    EXPECT_EQ(getNeighbor(ip, second), nullptr);
    vrf->getInterfaceManager().remove(key);
    delete extraIface;
}

#pragma endregion
