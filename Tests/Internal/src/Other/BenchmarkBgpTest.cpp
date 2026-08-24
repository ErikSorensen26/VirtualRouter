// BenchmarkBgpTest.cpp

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <RCU.hpp>
#include <Logger.h>
#include <Global.h>
#include <VirtualRouter.h>
#include <MockFileSystem.hpp>
#include <MockTcpEngine.hpp>

#include "bgp/BgpProcess.h"
#include "bgp/BgpScope.h"
#include "bgp/af/ScopeAccessor.h"
#include "bgp/decision/BestPath.h"
#include "bgp/rib/RibTypes.hpp"
#include "bgp/attributes/AttributeManager.hpp"
#include "bgp/attributes/AttributeTypes.hpp"
#include "registry/components/router/BgpRegistry.h"
#include "core/routing/RoutingTable.h"
#include "core/routing/rib/RibEntry.hpp"
#include "interface/configs/InterfaceType.hpp"

using namespace routing::bgp;
using namespace transport::tcp;

namespace {

types::IPAddress mkV4(uint32_t hostOrder)
{
    types::IPAddress a;
    a.setV4(hostOrder);
    return a;
}

uint32_t splitmix32(uint32_t& state)
{
    state += 0x9E3779B9u;
    uint32_t z = state;
    z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
    z = (z ^ (z >> 13)) * 0xC2B2AE35u;
    return z ^ (z >> 16);
}

} // namespace

class BenchmarkBgpTest : public ::testing::Test
{
protected:
    cli::MockFileSystem fs;
    core::Global* global = nullptr;
    config::BgpRegistry bgpRegistry;
    BgpProcess* proc = nullptr;

    static constexpr uint32_t kLocalAs = 65001;

    void SetUp() override
    {
        utils::RCU::registerThread();
        utils::Logger::getInstance().initialize(false, false);

        core::GlobalProperties props(fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);

        global = new core::Global(props);
        global->getRoutingInstance()->getTcp().swapEngineForTesting(
            new MockTcpEngine(*global->getRoutingInstance()));
        bgpRegistry.get<config::Bgp::BGP_ROUTER_ID>().set(0x01010101); // 1.1.1.1
        proc = new BgpProcess(bgpRegistry, kLocalAs, *global);
    }

    void TearDown() override
    {
        delete proc;
        delete global;
        utils::RCU::unregisterThread();
    }

    BgpScope& scope()
    {
        if (auto it = proc->scopes.find(DEFAULT_VRF); it != proc->scopes.end())
            return it->second;

        auto* afVrf = proc->configs.get<config::Bgp::AF_VRF>().emplaceBack(std::string(DEFAULT_VRF));
        config::BgpAddressFamilyRegistry& afCfg = afVrf->get<config::BgpAfVrf::IPV4_UNICAST>().get();
        proc->enqueueAddressFamily({BGP_AFI_IPV4, BGP_SAFI_UNICAST}, &afCfg, DEFAULT_VRF);
        ScopeAccessor::getScheduler(proc->scopes.at(DEFAULT_VRF)).waitIdle();
        return proc->scopes.at(DEFAULT_VRF);
    }
};

TEST_F(BenchmarkBgpTest, BestPathDecisionThroughput)
{
    constexpr uint32_t kNumPeers    = 32;
    constexpr uint32_t kNumPrefixes = 50'000;

    AttributeManager& mgr = ScopeAccessor::getAttrMgr(scope());
    BestPathComparator cmp(scope());

    // Build kNumPeers distinct attribute sets up front (shared across all
    // prefixes -- realistic: a peer applies the same policy to every route).
    struct PeerAttrs { Attributes attrs; Path path; };
    std::vector<PeerAttrs> peerAttrs(kNumPeers);
    uint32_t rngState = 7;
    for (uint32_t p = 0; p < kNumPeers; ++p)
    {
        peerAttrs[p].attrs.origin = static_cast<uint8_t>(splitmix32(rngState) % 3);
        peerAttrs[p].attrs.localPref = 100 + (splitmix32(rngState) % 5) * 20;
        uint32_t pathLen = 1 + (splitmix32(rngState) % 6);
        AsPathSegment seg;
        seg.segmentType = 2; // AS_SEQUENCE
        for (uint32_t i = 0; i < pathLen; ++i)
            seg.asns.push_back(65100 + p * 10 + i);
        peerAttrs[p].attrs.asPath.push_back(seg);
        peerAttrs[p].path.family = {BGP_AFI_IPV4, BGP_SAFI_UNICAST};
        peerAttrs[p].path.nextHop = mkV4(0x0A000000 | p);
    }

    std::vector<uint32_t> attrIds(kNumPeers);
    for (uint32_t p = 0; p < kNumPeers; ++p)
        attrIds[p] = mgr.acquire(peerAttrs[p].attrs, peerAttrs[p].path);

    types::IPAddress dummyNbr = mkV4(0x0A0000FE);

    std::vector<InboundRoute<types::IPv4Prefix>> routes;
    routes.reserve(kNumPeers);
    for (uint32_t p = 0; p < kNumPeers; ++p)
    {
        InboundRoute<types::IPv4Prefix> r(mgr, attrIds[p], {}, nullptr);
        r.ebgp = true;
        r.peerAs = peerAttrs[p].attrs.asPath.front().asns.front();
        routes.push_back(std::move(r));
    }

    const auto t0 = std::chrono::steady_clock::now();

    uint64_t comparisons = 0;
    volatile uint32_t sink = 0;
    for (uint32_t pfx = 0; pfx < kNumPrefixes; ++pfx)
    {
        uint32_t bestIdx = 0;
        for (uint32_t p = 1; p < kNumPeers; ++p)
        {
            ++comparisons;
            if (cmp.better(routes[p], dummyNbr, routes[bestIdx], dummyNbr))
                bestIdx = p;
        }
        sink += bestIdx;
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedSec = std::chrono::duration<double>(t1 - t0).count();
    const double perComparisonNs = elapsedSec * 1e9 / static_cast<double>(comparisons);
    const double prefixesPerSec = static_cast<double>(kNumPrefixes) / elapsedSec;

    printf("\n[BenchmarkBgp] --- Best-Path Decision Throughput ---\n");
    printf("  peers:              %u\n", kNumPeers);
    printf("  prefixes:           %u\n", kNumPrefixes);
    printf("  comparisons:        %lu (N-1 per prefix)\n", static_cast<unsigned long>(comparisons));
    printf("  elapsed:            %.4f s\n", elapsedSec);
    printf("  per-comparison:     %.1f ns  (BestPathComparator::better(), RFC 4271 9.1.2)\n", perComparisonNs);
    printf("  decision throughput:%.0f prefix-decisions/sec (%u-way best-of)\n", prefixesPerSec, kNumPeers);
    printf("  (sink=%u)\n", sink);
    fflush(stdout);

    for (uint32_t p = 0; p < kNumPeers; ++p)
        mgr.release(attrIds[p]);

    EXPECT_GT(prefixesPerSec, 0.0);
}

TEST_F(BenchmarkBgpTest, RibConvergence_MultiPeer)
{
    constexpr uint32_t kNumPeers        = 8;
    constexpr uint32_t kRoutesPerPeer   = 25'000;
    constexpr uint32_t kOverlapFraction = 4; // 1-in-4 prefixes contested across peers

    core::VirtualRouter* vrf = global->getRoutingInstance();
    core::RoutingTable& rt = vrf->getRib();

    interface::InterfaceKey iface(interface::InterfaceType::GIGABIT_ETHERNET, 0.0f);

    std::vector<core::RibEntry<uint32_t>*> entries;
    entries.reserve(static_cast<size_t>(kNumPeers) * kRoutesPerPeer);

    uint32_t rngState = 2024;
    std::vector<uint32_t> sharedPool(kRoutesPerPeer / kOverlapFraction);
    for (auto& p : sharedPool)
        p = splitmix32(rngState) & 0xFFFFFF00u;

    for (uint32_t peer = 0; peer < kNumPeers; ++peer)
    {
        for (uint32_t i = 0; i < kRoutesPerPeer; ++i)
        {
            auto* e = new core::RibEntry<uint32_t>();
            e->prefix = (i % kOverlapFraction == 0)
                ? sharedPool[i / kOverlapFraction]
                : (splitmix32(rngState) & 0xFFFFFF00u);
            e->length = 24;
            e->source = core::RouteSource::BGP;
            e->processId = peer;
            e->adminDistance = 20; // eBGP
            e->metric = splitmix32(rngState) % 100; // stand-in MED-derived ranking
            e->addNextHopInterface(iface.getId());
            entries.push_back(e);
        }
    }

    const size_t updatesPosted = entries.size();

    const auto t0 = std::chrono::steady_clock::now();
    rt.addRoutes<uint32_t>(entries);
    rt.wait<uint32_t>();
    const auto t1 = std::chrono::steady_clock::now();

    const double elapsedSec = std::chrono::duration<double>(t1 - t0).count();
    const size_t installedRoutes = rt.size<uint32_t>();
    const double routesPerSec = static_cast<double>(updatesPosted) / elapsedSec;

    printf("\n[BenchmarkBgp] --- RIB Convergence (multi-peer, contested prefixes) ---\n");
    printf("  peers:            %u\n", kNumPeers);
    printf("  updates posted:   %zu (%u/peer, 1-in-%u contested)\n",
           updatesPosted, kRoutesPerPeer, kOverlapFraction);
    printf("  distinct routes:  %zu (post best-path collapse)\n", installedRoutes);
    printf("  convergence time: %.3f s  (addRoutes batch -> best-path -> FIB publish, all peers)\n", elapsedSec);
    printf("  update throughput:%.0f updates/sec sustained\n", routesPerSec);
    fflush(stdout);

    EXPECT_GT(installedRoutes, 0u);
    EXPECT_LE(installedRoutes, updatesPosted);
}
