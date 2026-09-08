// BenchmarkRibMemoryTest.cpp

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <RCU.hpp>
#include <Logger.h>
#include <Global.h>
#include <VirtualRouter.h>
#include <core/routing/RoutingTable.h>
#include <core/routing/rib/RibEntry.hpp>
#include <core/routing/rib/RibBucket.hpp>
#include <core/routing/fib/Fib.hpp>
#include <interface/configs/InterfaceType.hpp>

#include "mocks/MockFileSystem.hpp"

namespace {

uint32_t splitmix32(uint32_t& state)
{
    state += 0x9E3779B9u;
    uint32_t z = state;
    z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
    z = (z ^ (z >> 13)) * 0xC2B2AE35u;
    return z ^ (z >> 16);
}

// Reads VmRSS (resident set size, in bytes) from /proc/self/status.
size_t currentRssBytes()
{
    FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return 0;
    size_t rssKb = 0;
    char line[256];
    while (std::fgets(line, sizeof(line), f))
    {
        if (std::strncmp(line, "VmRSS:", 6) == 0)
        {
            std::sscanf(line + 6, "%zu", &rssKb);
            break;
        }
    }
    std::fclose(f);
    return rssKb * 1024;
}

} // namespace

class BenchmarkRibMemoryTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        utils::Logger::getInstance().initialize(false, false);
        utils::RCU::registerThread();
    }
    void TearDown() override
    {
        utils::RCU::unregisterThread();
    }
};

TEST_F(BenchmarkRibMemoryTest, StaticStructSizes)
{
    printf("\n[BenchmarkRibMemory] --- Static sizeof() (IPv4, MAX_NEXTHOP=%d) ---\n", MAX_NEXTHOP);
    printf("  sizeof(NextHopPath<uint32_t>):        %4zu bytes\n", sizeof(core::NextHopPath<uint32_t>));
    printf("  sizeof(RibEntry<uint32_t>):           %4zu bytes  (control-plane candidate route)\n", sizeof(core::RibEntry<uint32_t>));
    printf("  sizeof(FibEntry<uint32_t>):            %4zu bytes  (forwarding-only, published to FIB)\n", sizeof(core::FibEntry<uint32_t>));
    printf("  sizeof(RibEntry<__uint128_t>):         %4zu bytes  (IPv6 control-plane)\n", sizeof(core::RibEntry<__uint128_t>));
    printf("  sizeof(FibEntry<__uint128_t>):          %4zu bytes  (IPv6 forwarding-only)\n", sizeof(core::FibEntry<__uint128_t>));
    printf("  sizeof(std::atomic<RibEntry<u32>*>):   %4zu bytes  (FIB leaf slot)\n", sizeof(std::atomic<core::RibEntry<uint32_t>*>));
    fflush(stdout);

    EXPECT_GT(sizeof(core::RibEntry<uint32_t>), 0u);
}

TEST_F(BenchmarkRibMemoryTest, MeasuredHeapDelta_100k_Routes)
{
    constexpr uint32_t kNumRoutes = 100'000;

    cli::MockFileSystem fs;
    core::GlobalProperties props(fs);
    props.enableDummies = true;
    props.enableRouting = false;
    props.threadPoolCapacity = (1 << 8);

    core::Global global(props);
    core::VirtualRouter* vrf = global.getRoutingInstance();
    core::RoutingTable& rt = vrf->getRib();

    interface::InterfaceKey iface(interface::InterfaceType::GIGABIT_ETHERNET, 0.0f);

    std::vector<core::RibEntry<uint32_t>*> entries;
    entries.reserve(kNumRoutes);
    uint32_t rngState = 55;
    for (uint32_t i = 0; i < kNumRoutes; ++i)
    {
        auto* e = new core::RibEntry<uint32_t>();
        e->prefix = splitmix32(rngState) & 0xFFFFFF00u;
        e->length = 24;
        e->source = core::RouteSource::STATIC;
        e->processId = 0;
        e->adminDistance = 1;
        e->metric = 0;
        e->addNextHopInterface(iface.getId());
        entries.push_back(e);
    }

    const size_t before = currentRssBytes();

    rt.addRoutes<uint32_t>(entries);
    rt.wait<uint32_t>();

    const size_t after = currentRssBytes();
    const size_t installedRoutes = rt.size<uint32_t>();

    const int64_t deltaBytes = static_cast<int64_t>(after) - static_cast<int64_t>(before);
    const double bytesPerRoute = installedRoutes
        ? static_cast<double>(deltaBytes) / static_cast<double>(installedRoutes)
        : 0.0;

    printf("\n[BenchmarkRibMemory] --- Measured RSS Delta (%u distinct /24 routes) ---\n", kNumRoutes);
    printf("  method:            /proc/self/status VmRSS before/after addRoute+wait, single-threaded\n");
    printf("  installed routes:  %zu\n", installedRoutes);
    printf("  RSS before:        %.2f MB\n", static_cast<double>(before) / 1e6);
    printf("  RSS after:         %.2f MB\n", static_cast<double>(after) / 1e6);
    printf("  delta:             %.2f MB\n", static_cast<double>(deltaBytes) / 1e6);
    printf("  bytes/route:       %.1f  (includes RibBucket+vector, prefix-map entry, LPC-Trie nodes, FIB copy;\n");
    printf("                     this is an ASan build, so also includes ASan redzone/shadow overhead --\n");
    printf("                     an upper bound, not the bare allocator cost of a release build)\n");
    printf("  (sizeof(RibEntry<u32>) alone = %zu bytes -- delta above is the full live-RIB cost)\n",
           sizeof(core::RibEntry<uint32_t>));
    fflush(stdout);

    EXPECT_GT(installedRoutes, 0u);
}
