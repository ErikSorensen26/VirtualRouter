// BenchmarkOspfTest.cpp

#include <cassert>
#include <cstdint>
#include <gtest/gtest.h>
#include <ospf/OspfProcess.h>
#include <ospf/interface/OspfInterface.h>
#include <ospf/interface/InterfaceManager.h>
#include <ospf/interface/InterfaceTimers.h>
#include <ospf/interface/InterfaceId.hpp>
#include <ospf/neighbor/Neighbor.h>
#include <ospf/neighbor/NeighborTable.h>
#include <ospf/area/Area.h>
#include <ospf/area/IntraOriginator.h>
#include <ospf/ospfv2/area/IntraOriginatorV2.h>
#include <ospf/ospfv2/database/RouterLsaV2.hpp>
#include <ospf/database/LsdbTable.h>
#include <ospf/OspfTypes.hpp>
#include <ospf/spf/SpfTopology.h>
#include <ospf/spf/SpfEngine.h>
#include <ospf/spf/SpfTypes.hpp>
#include <ospf/topology/TopologyTable.h>
#include <ospf/topology/RoutingTable.h>
#include <ByteUtils.hpp>
#include <VirtualRouter.h>
#include <registry/config/FieldAccessor.hpp>
#include <types/IPAddress.h>
#include <mutex>

#include "mocks/MockInterface.hpp"
#include "mocks/MockFileSystem.hpp"

using namespace routing::ospf;

class OspfBenchmarkTest : public ::testing::Test
{
protected:
    cli::MockFileSystem fs;
    core::Global* global = nullptr;
    interface::MockInterface* mockInterface = nullptr;
    core::VirtualRouter* vrf = nullptr;
    interface::InterfaceKey mKey;

    OspfProcess* ospfInstance = nullptr;
    OspfInterface* ospfInterface = nullptr;

    types::IPv4Address ipIntv4 = 0xC0A80101; // 192.168.1.1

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

        mockInterface->enableIPs();
        mockInterface->enableShutdown();
        mockInterface->setIPv4({ipIntv4.addr, 24, true}, false);

        EXPECT_CALL(*mockInterface, enqueuePacket(::testing::_)).Times(::testing::AnyNumber());

        config::OspfRegistry* ospfReg = vrf->getConfigs().get<&config::VrfRegistry::ROUTER_OSPF>().emplaceBack(1);
        ASSERT_NE(ospfReg, nullptr);
        ospfInstance = &vrf->addOspf(*ospfReg, 1);
        ospfInstance->configs.get<&config::OspfRegistry::LSA_THROTTLE_HOLD>().set(0);
        ospfInstance->configs.get<&config::OspfRegistry::LSA_THROTTLE_MAX>().set(0);
        ospfInstance->configs.get<&config::OspfRegistry::LSA_ARRIVAL>().set(0);
        ospfInstance->calculateRID();
        {
            std::lock_guard lock(ospfInstance->scheduler.getLock());
            ospfInstance->insureArea(0);
        }
        ospfInstance->scheduler.waitScheduled();
        {
            std::lock_guard lock(ospfInstance->scheduler.getLock());
            ospfInterface = static_cast<OspfInterface*>(&ospfInstance->ifaceMgr.createInterface(
                *mockInterface, OspfInterfaceId(ipIntv4.addr, 0)));
        }
        ospfInstance->scheduler.waitScheduled();
    }

    void TearDown() override
    {
        ospfInstance->scheduler.waitScheduled();
        mockInterface->blockEnqueues();
        vrf->removeOspf(1);
        vrf->getInterfaceManager().remove(mKey);
        delete mockInterface;
        delete global;
        utils::RCU::unregisterThread();
    }

    void wait(OspfProcess* process = nullptr)
    {
        (process ? process : ospfInstance)->scheduler.waitScheduled();
    }

    template <typename Pred>
    LsaRecord* waitForLsa(const LsaKey& key, Pred pred, Area* area = nullptr, OspfProcess* process = nullptr)
    {
        for (int i = 0; i < 50; ++i)
        {
            LsaRecord* record = nullptr;
            {
                std::lock_guard lock(getSchedulerLock(process));
                record = getLsdb(area).find(key);
            }
            if (record && pred(*record))
                return record;
            wait(process);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return nullptr;
    }
    LsaRecord* waitForLsa(const LsaKey& key, Area* area = nullptr, OspfProcess* process = nullptr)
    {
        return waitForLsa(key, [](const LsaRecord&) { return true; }, area, process);
    }

    Area& getArea(uint32_t areaId = 0, OspfProcess* proc = nullptr)
    {
        OspfProcess* p = proc ? proc : ospfInstance;
        if (Area* existing = p->getArea(areaId); existing)
            return *existing;
        std::lock_guard lock(p->scheduler.getLock());
        return p->insureArea(areaId);
    }
    LsdbTable& getLsdb(Area* area = nullptr)
        { return (area ? area : &getArea(0))->lsdb; }
    std::recursive_mutex& getSchedulerLock(OspfProcess* process = nullptr)
        { return (process ? process : ospfInstance)->scheduler.getLock(); }
    IntraOriginatorV2& getIntraOriginatorV2(Area* area = nullptr)
        { return static_cast<IntraOriginatorV2&>((area ? area : &getArea(0))->originator); }
    SpfManager& getSpfManager(Area* area = nullptr)
        { return (area ? area : &getArea(0))->spfMgr; }
    config::OspfRegistry& getConfigs(OspfProcess* proc = nullptr)
        { return *const_cast<config::OspfRegistry*>(reinterpret_cast<volatile config::OspfRegistry*>(const_cast<config::OspfRegistry*>(&(proc ? proc : ospfInstance)->configs))); }

    void fullRefreshV2(Area* area = nullptr)
    {
        Area* a = area ? area : &getArea(0);
        IntraOriginatorV2& orig = getIntraOriginatorV2(a);
        std::lock_guard lock(a->process.scheduler.getLock());
        orig.fullRefresh();
    }

    template <typename Policy>
    std::optional<Area::Result> processLsa(IncomingLsaContext& ctx, LsaBody& body, Area* area = nullptr)
    {
        Area* a = area ? area : &getArea(0);
        std::lock_guard lock(a->process.scheduler.getLock());
        return a->processLsa<Policy>(ctx, body);
    }

    Neighbor* addNeighbor(uint32_t routerId, const types::IPAddress& ip,
                          Neighbor::State targetState = Neighbor::State::TWOWAY,
                          OspfInterface* iface = nullptr, bool unicast = false)
    {
        OspfInterface* ifacePtr = iface ? iface : ospfInterface;
        std::lock_guard lock(ifacePtr->process.scheduler.getLock());
        Neighbor* nbr = ifacePtr->ntable.createNeighbor(routerId, ip, unicast);

        types::Mac neighborMac = 0x112233445566;
        ifacePtr->iface.arp.addArpEntry(ip.v4(), neighborMac);

        static const Neighbor::State order[] = {
            Neighbor::State::INIT, Neighbor::State::TWOWAY, Neighbor::State::EXSTART,
            Neighbor::State::EXCHANGE, Neighbor::State::LOADING, Neighbor::State::FULL,
        };
        for (auto s : order)
        {
            nbr->setState(s);
            if (s == targetState) break;
        }
        return nbr;
    }
};

static void runSpfRingBenchmark(uint32_t kNumRouters,
                                 std::function<Neighbor*(uint32_t)> addNeighborFn,
                                 std::function<void()> fullRefreshFn,
                                 std::function<LsaRecord*(const LsaKey&)> waitForLsaFn,
                                 std::function<std::optional<Area::Result>(IncomingLsaContext&, LsaBody&)> processLsaFn,
                                 std::function<SpfManager&()> getSpfMgrFn,
                                 uint32_t selfRid, uint32_t firstRingRid)
{
    types::IPAddress nbrIp(types::IPv4Address{firstRingRid});
    addNeighborFn(firstRingRid);
    fullRefreshFn();
    waitForLsaFn(LsaKey(OSPFV2_LSA_ROUTER, selfRid, selfRid));

    std::vector<uint32_t> ringRids;
    ringRids.reserve(kNumRouters);
    for (uint32_t i = 0; i < kNumRouters; ++i)
        ringRids.push_back(0x0B000000u + i + 1); // 11.0.0.1, 11.0.0.2, ...

    uint32_t seq = routing::OSPF_INITIAL_SEQUENCE;
    for (uint32_t i = 0; i < kNumRouters; ++i)
    {
        uint32_t rid  = ringRids[i];
        uint32_t next = (i + 1 < kNumRouters) ? ringRids[i + 1] : selfRid;
        uint32_t prev = (i > 0) ? ringRids[i - 1] : firstRingRid;

        RouterLsaV2 lsa;
        lsa.flags = 0;
        lsa.links.push_back({.linkId = next, .linkData = rid, .type = 1, .metric = 10});
        lsa.links.push_back({.linkId = prev, .linkData = rid, .type = 1, .metric = 10});

        LsaKey key(OSPFV2_LSA_ROUTER, rid, rid);
        LsaHeader hdr;
        hdr.sequence = seq;
        hdr.age = 0;
        IncomingLsaContext ctx = {.key = key, .header = hdr, .checksumValid = true};
        LsaBody body{lsa};
        processLsaFn(ctx, body);
    }

    {
        RouterLsaV2 selfLsa;
        selfLsa.flags = 0;
        selfLsa.links.push_back({.linkId = firstRingRid, .linkData = selfRid, .type = 1, .metric = 10});
        selfLsa.links.push_back({.linkId = ringRids.back(), .linkData = selfRid, .type = 1, .metric = 10});
        auto* existingSelf = waitForLsaFn(LsaKey(OSPFV2_LSA_ROUTER, selfRid, selfRid));
        LsaKey selfKey(OSPFV2_LSA_ROUTER, selfRid, selfRid);
        LsaHeader selfHdr;
        selfHdr.sequence = (existingSelf ? existingSelf->header.sequence : routing::OSPF_INITIAL_SEQUENCE) + 1;
        selfHdr.age = 0;
        IncomingLsaContext selfCtx = {.key = selfKey, .header = selfHdr, .checksumValid = true};
        LsaBody selfBody{selfLsa};
        processLsaFn(selfCtx, selfBody);
    }

    for (uint32_t rid : ringRids)
        ASSERT_NE(waitForLsaFn(LsaKey(OSPFV2_LSA_ROUTER, rid, rid)), nullptr) << "ring LSA " << rid << " failed to install";

    SpfTopology<PolicyV2> topo(getSpfMgrFn());
    SpfEngine engine(getSpfMgrFn());

    const auto t0 = std::chrono::steady_clock::now();
    SpfResult result = engine.run<PolicyV2>(topo);
    const auto t1 = std::chrono::steady_clock::now();

    const double elapsedUs = std::chrono::duration<double, std::micro>(t1 - t0).count();

    printf("\n[BenchmarkOspf] --- SPF Recompute (%u-router ring + self) ---\n", kNumRouters + 1);
    printf("  method:       SpfEngine::run<PolicyV2> (RFC 2328 16.1 Dijkstra), full recompute\n");
    printf("  vertices:     %zu resolved in SPF tree\n", result.nodes.size());
    printf("  recompute:    %.1f us\n", elapsedUs);
    fflush(stdout);

    EXPECT_EQ(result.nodes.size(), static_cast<size_t>(kNumRouters) + 1);
}

TEST_F(OspfBenchmarkTest, Benchmark_SpfRecompute_50Router_Ring)
{
    getConfigs().get<&config::OspfRegistry::LSA_ARRIVAL>().set(0);
    uint32_t selfRid = ospfInstance->getRouterId();

    runSpfRingBenchmark(
        50,
        [this](uint32_t rid) { return addNeighbor(rid, types::IPAddress(types::IPv4Address{rid}), Neighbor::State::FULL); },
        [this]() { fullRefreshV2(); wait(); },
        [this](const LsaKey& k) { return waitForLsa(k); },
        [this](IncomingLsaContext& ctx, LsaBody& body) { return processLsa<PolicyV2>(ctx, body); },
        [this]() -> SpfManager& { return getSpfManager(); },
        selfRid, 0x0B000000u + 1);

    getConfigs().get<&config::OspfRegistry::LSA_ARRIVAL>().set(1000);
}

TEST_F(OspfBenchmarkTest, Benchmark_SpfRecompute_500Router_Ring)
{
    getConfigs().get<&config::OspfRegistry::LSA_ARRIVAL>().set(0);
    uint32_t selfRid = ospfInstance->getRouterId();

    runSpfRingBenchmark(
        500,
        [this](uint32_t rid) { return addNeighbor(rid, types::IPAddress(types::IPv4Address{rid}), Neighbor::State::FULL); },
        [this]() { fullRefreshV2(); wait(); },
        [this](const LsaKey& k) { return waitForLsa(k); },
        [this](IncomingLsaContext& ctx, LsaBody& body) { return processLsa<PolicyV2>(ctx, body); },
        [this]() -> SpfManager& { return getSpfManager(); },
        selfRid, 0x0B000000u + 1);

    getConfigs().get<&config::OspfRegistry::LSA_ARRIVAL>().set(1000);
}
