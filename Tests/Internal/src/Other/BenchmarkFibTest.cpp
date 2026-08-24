// BenchmarkFibTest.cpp

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <pthread.h>
#include <random>
#include <sched.h>
#include <vector>

#include <RCU.hpp>
#include <Logger.h>
#include <Global.h>
#include <VirtualRouter.h>
#include <MockFileSystem.hpp>
#include <core/routing/fib/Fib.hpp>
#include <core/routing/RoutingTable.h>
#include <core/routing/rib/RibEntry.hpp>
#include <interface/configs/InterfaceType.hpp>

namespace {

// Percentile helper over an already-collected sample of per-op nanosecond costs.
double percentile(std::vector<uint64_t>& sorted, double p)
{
    if (sorted.empty()) return 0.0;
    size_t idx = static_cast<size_t>(p * static_cast<double>(sorted.size() - 1));
    return static_cast<double>(sorted[idx]);
}

constexpr uint32_t kBatchSize = 64;

uint32_t splitmix32(uint32_t& state)
{
    state += 0x9E3779B9u;
    uint32_t z = state;
    z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
    z = (z ^ (z >> 13)) * 0xC2B2AE35u;
    return z ^ (z >> 16);
}

} // namespace

class BenchmarkFibTest : public ::testing::Test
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

TEST_F(BenchmarkFibTest, FibLookupLatency_100k_Prefixes)
{
    constexpr uint32_t kNumPrefixes = 100'000;
    constexpr uint32_t kNumLookups  = 2'000'000;

    core::Fib<uint32_t> fib;
    std::vector<core::Fib<uint32_t>::FibEntry> slots(kNumPrefixes);

    uint32_t rngState = 12345;
    std::vector<uint32_t> prefixes;
    prefixes.reserve(kNumPrefixes);

    // Populate with /24s spread across the full IPv4 space (worst case for
    // trie depth vs. a clustered table, and realistic for a DFZ-shaped RIB).
    core::RibEntry<uint32_t> dummy{};
    for (uint32_t i = 0; i < kNumPrefixes; ++i)
    {
        uint32_t addr = splitmix32(rngState) & 0xFFFFFF00u;
        prefixes.push_back(addr);
        slots[i].store(&dummy, std::memory_order_relaxed);
        fib.insert(addr, 24, &slots[i]);
    }

    // Default route so every lookup hits something (measures the realistic
    // "always resolves" path rather than mixing in nullptr-return misses).
    core::Fib<uint32_t>::FibEntry defaultSlot;
    defaultSlot.store(&dummy, std::memory_order_relaxed);
    fib.insert(uint32_t{0}, 0, &defaultSlot);

    std::vector<uint32_t> targets;
    targets.reserve(kNumLookups);
    for (uint32_t i = 0; i < kNumLookups; ++i)
    {
        if (i % 5 != 0)
            targets.push_back(prefixes[splitmix32(rngState) % kNumPrefixes] | (splitmix32(rngState) & 0xFFu));
        else
            targets.push_back(splitmix32(rngState));
    }

    // Warmup: fault in all trie node pages before timing.
    volatile uint64_t sink = 0;
    for (uint32_t i = 0; i < 200'000; ++i)
        sink += reinterpret_cast<uintptr_t>(fib.lookup(targets[i % targets.size()]));

    const uint32_t numBatches = kNumLookups / kBatchSize;
    std::vector<uint64_t> samplesNs; // one sample per batch = mean ns/lookup over that batch
    samplesNs.reserve(numBatches);

    for (uint32_t b = 0; b < numBatches; ++b)
    {
        const uint32_t base = b * kBatchSize;
        auto t0 = std::chrono::steady_clock::now();
        for (uint32_t i = 0; i < kBatchSize; ++i)
            sink += reinterpret_cast<uintptr_t>(fib.lookup(targets[base + i]));
        auto t1 = std::chrono::steady_clock::now();
        uint64_t batchNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        samplesNs.push_back(batchNs / kBatchSize);
    }

    std::sort(samplesNs.begin(), samplesNs.end());
    double p50  = percentile(samplesNs, 0.50);
    double p90  = percentile(samplesNs, 0.90);
    double p99  = percentile(samplesNs, 0.99);
    double p999 = percentile(samplesNs, 0.999);
    double mean = 0;
    for (auto v : samplesNs) mean += static_cast<double>(v);
    mean /= static_cast<double>(samplesNs.size());

    printf("\n[BenchmarkFib] --- FIB Lookup Latency (%u prefixes, %u lookups) ---\n",
           kNumPrefixes, kNumLookups);
    printf("  method:  std::chrono::steady_clock around batches of %u lookups (%u batches),\n", kBatchSize, numBatches);
    printf("           amortized ns/lookup per batch, single thread\n");
    printf("  mean:    %8.2f ns/lookup\n", mean);
    printf("  p50:     %8.2f ns/lookup\n", p50);
    printf("  p90:     %8.2f ns/lookup\n", p90);
    printf("  p99:     %8.2f ns/lookup\n", p99);
    printf("  p99.9:   %8.2f ns/lookup\n", p999);
    printf("  (sink=%lu, prevents optimizing away the lookups)\n", static_cast<unsigned long>(sink));
    fflush(stdout);

    EXPECT_LT(p50, 100000.0) << "sanity bound — lookup should be sub-100us even under noise";
}

TEST_F(BenchmarkFibTest, FibLookupLatency_1M_Prefixes)
{
    constexpr uint32_t kNumPrefixes = 1'000'000;
    constexpr uint32_t kNumLookups  = 1'000'000;

    core::Fib<uint32_t> fib;
    std::vector<core::Fib<uint32_t>::FibEntry> slots(kNumPrefixes);

    uint32_t rngState = 999;
    std::vector<uint32_t> prefixes;
    prefixes.reserve(kNumPrefixes);

    core::RibEntry<uint32_t> dummy{};
    for (uint32_t i = 0; i < kNumPrefixes; ++i)
    {
        uint32_t addr = splitmix32(rngState) & 0xFFFFFF00u;
        prefixes.push_back(addr);
        slots[i].store(&dummy, std::memory_order_relaxed);
        fib.insert(addr, 24, &slots[i]);
    }

    core::Fib<uint32_t>::FibEntry defaultSlot;
    defaultSlot.store(&dummy, std::memory_order_relaxed);
    fib.insert(uint32_t{0}, 0, &defaultSlot);

    std::vector<uint32_t> targets;
    targets.reserve(kNumLookups);
    for (uint32_t i = 0; i < kNumLookups; ++i)
        targets.push_back(prefixes[splitmix32(rngState) % kNumPrefixes] | (splitmix32(rngState) & 0xFFu));

    volatile uint64_t sink = 0;
    for (uint32_t i = 0; i < 200'000; ++i)
        sink += reinterpret_cast<uintptr_t>(fib.lookup(targets[i % targets.size()]));

    const uint32_t numBatches = kNumLookups / kBatchSize;
    std::vector<uint64_t> samplesNs;
    samplesNs.reserve(numBatches);
    for (uint32_t b = 0; b < numBatches; ++b)
    {
        const uint32_t base = b * kBatchSize;
        auto t0 = std::chrono::steady_clock::now();
        for (uint32_t i = 0; i < kBatchSize; ++i)
            sink += reinterpret_cast<uintptr_t>(fib.lookup(targets[base + i]));
        auto t1 = std::chrono::steady_clock::now();
        uint64_t batchNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        samplesNs.push_back(batchNs / kBatchSize);
    }

    std::sort(samplesNs.begin(), samplesNs.end());
    printf("\n[BenchmarkFib] --- FIB Lookup Latency (%u prefixes, %u lookups) ---\n",
           kNumPrefixes, kNumLookups);
    printf("  method: batches of %u lookups (%u batches), amortized ns/lookup per batch\n", kBatchSize, numBatches);
    printf("  p50:   %8.2f ns/lookup\n", percentile(samplesNs, 0.50));
    printf("  p99:   %8.2f ns/lookup\n", percentile(samplesNs, 0.99));
    printf("  p99.9: %8.2f ns/lookup\n", percentile(samplesNs, 0.999));
    printf("  (sink=%lu)\n", static_cast<unsigned long>(sink));
    fflush(stdout);

    SUCCEED();
}

TEST_F(BenchmarkFibTest, FibLookupLatency_1M_Prefixes_100M_Lookups_Average)
{
    constexpr uint32_t kNumPrefixes   = 1'000'000;
    constexpr uint32_t kLookupsPerPass = 1'000'000;
    constexpr uint32_t kNumPasses      = 100;
    constexpr uint64_t kNumLookups     = static_cast<uint64_t>(kLookupsPerPass) * kNumPasses;

    {
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(1, &cpuset);
        pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);
    }

    core::Fib<uint32_t> fib;
    std::vector<core::Fib<uint32_t>::FibEntry> slots(kNumPrefixes);

    uint32_t rngState = 999;
    std::vector<uint32_t> prefixes;
    prefixes.reserve(kNumPrefixes);

    core::RibEntry<uint32_t> dummy{};
    for (uint32_t i = 0; i < kNumPrefixes; ++i)
    {
        uint32_t addr = splitmix32(rngState) & 0xFFFFFF00u;
        prefixes.push_back(addr);
        slots[i].store(&dummy, std::memory_order_relaxed);
        fib.insert(addr, 24, &slots[i]);
    }

    core::Fib<uint32_t>::FibEntry defaultSlot;
    defaultSlot.store(&dummy, std::memory_order_relaxed);
    fib.insert(uint32_t{0}, 0, &defaultSlot);

    std::vector<uint32_t> targets(kLookupsPerPass);
    auto fillTargets = [&]() {
        for (uint32_t i = 0; i < kLookupsPerPass; ++i)
            targets[i] = prefixes[splitmix32(rngState) % kNumPrefixes] | (splitmix32(rngState) & 0xFFu);
    };

    // Warmup: fault in all trie node pages before timing.
    volatile uint64_t sink = 0;
    fillTargets();
    for (uint32_t i = 0; i < kLookupsPerPass; ++i)
        sink += reinterpret_cast<uintptr_t>(fib.lookup(targets[i]));

    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t pass = 0; pass < kNumPasses; ++pass)
    {
        fillTargets();
        for (uint32_t i = 0; i < kLookupsPerPass; ++i)
            sink += reinterpret_cast<uintptr_t>(fib.lookup(targets[i]));
    }
    const auto t1 = std::chrono::steady_clock::now();

    const uint64_t totalNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    const double avgNs = static_cast<double>(totalNs) / static_cast<double>(kNumLookups);

    printf("\n[BenchmarkFib] --- FIB Lookup Latency, average only (%u prefixes, %u passes x %u lookups = %lu total) ---\n",
           kNumPrefixes, kNumPasses, kLookupsPerPass, static_cast<unsigned long>(kNumLookups));
    printf("  method:   single steady_clock bracket around all %u passes together, total/count\n", kNumPasses);
    printf("  pinned:   isolated core 1 (best-effort)\n");
    printf("  total time: %.3f s\n", static_cast<double>(totalNs) / 1e9);
    printf("  average:    %8.3f ns/lookup\n", avgNs);
    printf("  (sink=%lu, prevents optimizing away the lookups)\n", static_cast<unsigned long>(sink));
    fflush(stdout);

    SUCCEED();
}

TEST_F(BenchmarkFibTest, RibRouteInstallThroughput)
{
    constexpr uint32_t kNumRoutes = 200'000;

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
    uint32_t rngState = 42;
    for (uint32_t i = 0; i < kNumRoutes; ++i)
    {
        auto* e = new core::RibEntry<uint32_t>();
        e->prefix = (splitmix32(rngState) & 0xFFFFFF00u);
        e->length = 24;
        e->source = core::RouteSource::STATIC;
        e->processId = 0;
        e->adminDistance = 1;
        e->metric = 0;
        e->addNextHopInterface(iface.getId());
        entries.push_back(e);
    }

    const auto t0 = std::chrono::steady_clock::now();
    rt.addRoutes<uint32_t>(entries);

    rt.wait<uint32_t>();
    const auto t1 = std::chrono::steady_clock::now();

    const double elapsedSec = std::chrono::duration<double>(t1 - t0).count();
    const size_t installedRoutes = rt.size<uint32_t>();
    const double routesPerSec = static_cast<double>(installedRoutes) / elapsedSec;

    printf("\n[BenchmarkFib] --- RIB Route-Install Throughput ---\n");
    printf("  routes posted:    %u\n", kNumRoutes);
    printf("  routes installed: %zu (distinct /24 prefixes; some overlap expected at this sample size)\n", installedRoutes);
    printf("  elapsed:          %.3f s\n", elapsedSec);
    printf("  install rate:     %.0f routes/sec (addRoutes batch -> best-path -> FIB publish, single writer thread)\n",
           routesPerSec);
    fflush(stdout);

    EXPECT_GT(installedRoutes, 0u);
}
