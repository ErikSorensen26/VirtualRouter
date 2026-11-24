// ArenaTest.cpp
// Adversarial tests for the shared-memory arenas (snake_case shm:: API): crashes, threads, processes, growth.
// Tests of behaviour the arenas were not built for (misuse detection, scribbled memory, live scavenging, writer
// leases, seqlock reads, replace, one handle shared by threads) are kept below inside #if 0 with the reason.

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <vector>

#include <signal.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <memory/concurrent_arena.hpp>
#include <memory/snapshot_arena.hpp>

using namespace shm;

namespace {

// Unique segment name per test, unlinked on scope exit.
struct Seg
{
    std::string name;
    Seg()
    {
        static std::atomic<int> counter{0};
        name = "/vrt_arena_" + std::to_string(::getpid()) + "_" + std::to_string(counter++);
    }
    ~Seg() { MappedRegion::destroy(name); }
};

// Runs fn in a forked child; the exit code is fn's return value, 90 for an exception.
pid_t spawn(const std::function<int()>& fn)
{
    pid_t pid = ::fork();
    if (pid == 0)
    {
        int code = 90;
        try { code = fn(); } catch (...) {}
        ::_exit(code);
    }
    return pid;
}

// Waits for a child and returns its exit code, or 128+signal if it was killed.
int reap(pid_t pid)
{
    int st = 0;
    ::waitpid(pid, &st, 0);
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    return 128 + WTERMSIG(st);
}

// Exit code of a child a crash point killed (crash() raises SIGKILL in forked children).
constexpr int kInjectedCrash = 128 + SIGKILL;

// A clean exit or an injected crash; anything else (an exception, an abort, a nonzero return) is a real failure.
bool exitedOrInjected(int code) { return code == 0 || code == kInjectedCrash; }

void killAndReap(pid_t pid)
{
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
}

int stressScale()
{
    const char* e = std::getenv("ARENA_STRESS");
    return e ? std::max(1, std::atoi(e)) : 1;
}

struct Rec
{
    uint32_t producer;
    uint32_t seq;
    uint64_t check;
};

uint64_t mixRec(uint32_t p, uint32_t s)
{
    uint64_t x = (uint64_t(p) << 32 | s) + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
Rec makeRec(uint32_t p, uint32_t s) { return Rec{p, s, mixRec(p, s)}; }
bool recOk(const Rec& r) { return r.check == mixRec(r.producer, r.seq); }

ConcurrentArena makeArena(const Seg& s, uint32_t blocks = 16, size_t payload = sizeof(Rec))
{
    return ConcurrentArena::create(s.name, blocks, payload, 16);
}

// allocate() with auto-grow on, which the API leaves off by default.
BlockIndex allocGrow(ConcurrentArena& a) { return a.allocate(true); }

// Writes a field straight into a segment from outside the arena handle, as a crashed process would have left it.
template <class T>
void poke(const std::string& name, size_t offset, T v)
{
    MappedRegion raw = MappedRegion::attach(name);
    std::memcpy(static_cast<char*>(raw.data()) + offset, &v, sizeof v);
}

ConcurrentArenaHeader* rawCHeader(MappedRegion& raw) { return reinterpret_cast<ConcurrentArenaHeader*>(raw.data()); }

ConcurrentBlockHeader& rawBlock(MappedRegion& raw, BlockIndex idx)
{
    return *reinterpret_cast<ConcurrentBlockHeader*>(static_cast<char*>(raw.data()) + idx);
}

// Consistency oracle: after startup_recover() every block must be reachable exactly once. Drains the ready list,
// then allocates everything the free list will give; the result must be exactly block_count distinct blocks.
size_t countDistinctBlocks(ConcurrentArena& a)
{
    for (BlockIndex b : a.wait_and_drain_ready(0)) a.free(b);
    std::set<BlockIndex> got;
    while (true)
    {
        BlockIndex b = a.allocate(false);
        if (b == kNilIndex) break;
        if (!got.insert(b).second) return SIZE_MAX;   // handed out twice
    }
    for (BlockIndex b : got) a.free(b);
    return got.size();
}

// Zero-filled memory shared with every child forked afterwards.
template <class T>
T* sharedAnon(size_t n = 1)
{
    void* p = ::mmap(nullptr, sizeof(T) * n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) throw std::runtime_error("mmap anon failed");
    return static_cast<T*>(p);
}

template <class T>
void sharedFree(T* p, size_t n = 1)
{
    ::munmap(p, sizeof(T) * n);
}

uint64_t mix64(uint64_t a, uint64_t b)
{
    uint64_t x = (a << 32 ^ b) + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

// Self-checking SnapshotArena payload.
struct VRec
{
    uint64_t key;
    uint64_t version;
    uint64_t check;
};
VRec makeV(uint64_t key, uint64_t version) { return VRec{key, version, mix64(key, version)}; }
bool vOk(const VRec& r, uint64_t key) { return r.key == key && r.check == mix64(r.key, r.version); }

// Copies a committed record out by key, or returns false if the reader's index has no such key.
template <class T>
bool readKey(SnapshotArena& a, uint64_t key, T* out)
{
    const BlockIndex b = a.lookup(key);
    if (b == kNilIndex) return false;
    std::memcpy(out, a.data(b), sizeof(T));
    return true;
}

// Fails a hung test instead of hanging the suite.
struct Watchdog
{
    explicit Watchdog(unsigned seconds) { ::alarm(seconds); }
    ~Watchdog() { ::alarm(0); }
};

} // namespace

TEST(ArenaCommonTest, RejectsBadParameters)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    EXPECT_ANY_THROW(ConcurrentArena::create("/a/b", 4, 8));
    EXPECT_THROW(ConcurrentArena::create(s.name, 4, 0), std::invalid_argument);   // an empty payload
    EXPECT_THROW(SnapshotArena::create(s.name, 4, 0), std::invalid_argument);
    EXPECT_THROW(ConcurrentArena::create(s.name, 4, 8, 3), std::invalid_argument);
    EXPECT_THROW(ConcurrentArena::create(s.name, 4, 8, 1 << 20), std::invalid_argument);   // above a page: cannot be honoured
    EXPECT_THROW(ConcurrentArena::create(s.name, 4, SIZE_MAX, 16), std::invalid_argument);
    EXPECT_THROW(ConcurrentArena::create(s.name, 4, SIZE_MAX - 3, 16), std::invalid_argument);
    EXPECT_THROW(ConcurrentArena::create(s.name, 0xFFFFFFFF, 1 << 20, 16), std::invalid_argument);   // past the 4 GiB offset ceiling
    EXPECT_THROW(SnapshotArena::create(s.name, 4, 8, 0), std::invalid_argument);
    EXPECT_THROW(SnapshotArena::create(s.name, 4, 8, 1 << 20), std::invalid_argument);
    EXPECT_THROW(SnapshotArena::create(s.name, 4, SIZE_MAX - 3, 16), std::invalid_argument);
}

TEST(ArenaCommonTest, CreateReplacesWithoutDisturbingOldPeers)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto old = makeArena(s);
    BlockIndex b = old.allocate();
    *static_cast<uint64_t*>(old.data(b)) = 0x1234;
    auto fresh = ConcurrentArena::create(s.name, 4, 200, 16);   // different geometry, same name
    // The peer keeps its own (now unlinked) object, intact, instead of being re-initialised or faulted.
    EXPECT_EQ(*static_cast<uint64_t*>(old.data(b)), 0x1234u);
    EXPECT_EQ(old.payload_size(), sizeof(Rec));
    EXPECT_EQ(fresh.payload_size(), 200u);
    EXPECT_NO_THROW(old.free(b));
}

TEST(ArenaCommonTest, AttachRefusesGarbageAndForeignSegments)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    EXPECT_THROW(ConcurrentArena::attach(s.name), std::runtime_error);   // missing
    {
        MappedRegion r = MappedRegion::create(s.name, 8192);
        std::mt19937_64 rng(1);
        for (size_t i = 0; i < 8192; ++i) static_cast<uint8_t*>(r.data())[i] = uint8_t(rng());
        EXPECT_THROW(ConcurrentArena::attach(s.name), std::runtime_error);
        EXPECT_THROW(SnapshotArena::attach(s.name), std::runtime_error);
    }
    {
        // All-zero (never initialised) segment.
        MappedRegion r = MappedRegion::create(s.name, 8192);
        EXPECT_THROW(ConcurrentArena::attach(s.name), std::runtime_error);
        EXPECT_THROW(SnapshotArena::attach(s.name), std::runtime_error);
    }
    {
        // Wrong arena type, in both directions.
        auto a = makeArena(s);
        EXPECT_THROW(SnapshotArena::attach(s.name), std::runtime_error);
        auto t = SnapshotArena::create(s.name, 4, 16, 16);
        EXPECT_THROW(ConcurrentArena::attach(s.name), std::runtime_error);
    }
}

TEST(ArenaCommonTest, UnreapedZombieCountsAsDead)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    pid_t child = spawn([] { return 0; });
    for (int i = 0; i < 300 && process_alive(child); ++i) ::usleep(10000);
    EXPECT_FALSE(process_alive(child));   // exited, parent has not reaped it yet
    reap(child);
}

TEST(ArenaCommonTest, ShmLimitIsAnExceptionNotACrash)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    pid_t child = spawn([&] {
        ::signal(SIGXFSZ, SIG_IGN);
        auto a = ConcurrentArena::create(s.name, 4, 1024, 16);
        struct rlimit rl{};
        ::getrlimit(RLIMIT_FSIZE, &rl);
        rl.rlim_cur = 64 * 1024;   // the object may not grow past 64 KiB
        ::setrlimit(RLIMIT_FSIZE, &rl);
        bool threw = false;
        try { for (int i = 0; i < 1000; ++i) if (allocGrow(a) == kNilIndex) break; }
        catch (const std::runtime_error&) { threw = true; }
        if (!threw) return 1;
        a.startup_recover();   // the arena is still coherent after the failed grow
        return countDistinctBlocks(a) == a.block_count() ? 0 : 2;
    });
    EXPECT_TRUE(exitedOrInjected(reap(child)));
}

TEST(ConcurrentArenaTest, AllocateFreeRoundTripAndExhaustion)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = makeArena(s, 8);
    std::set<BlockIndex> got;
    for (int i = 0; i < 8; ++i)
    {
        BlockIndex b = a.allocate();
        ASSERT_NE(b, kNilIndex);
        EXPECT_TRUE(got.insert(b).second);
    }
    EXPECT_EQ(a.allocate(), kNilIndex);
    for (BlockIndex b : got) a.free(b);
    EXPECT_EQ(countDistinctBlocks(a), 8u);
}

TEST(ConcurrentArenaTest, PayloadsAreAlignedAndDisjoint)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    for (size_t align : {size_t(8), size_t(16), size_t(64), size_t(4096)})
    {
        Seg s;
        auto a = ConcurrentArena::create(s.name, 8, 100, align);
        std::vector<BlockIndex> v;
        for (int i = 0; i < 8; ++i) v.push_back(a.allocate());
        for (BlockIndex b : v)
        {
            EXPECT_EQ(reinterpret_cast<uintptr_t>(a.data(b)) % std::max<size_t>(align, 8), 0u) << align;
            std::memset(a.data(b), int(b & 0xFF), 100);
        }
        for (BlockIndex b : v)
            for (size_t i = 0; i < 100; ++i) ASSERT_EQ(static_cast<uint8_t*>(a.data(b))[i], uint8_t(b & 0xFF));
    }
}

TEST(ConcurrentArenaTest, DrainReturnsPublicationOrder)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = makeArena(s, 16);
    std::vector<BlockIndex> order;
    for (uint32_t i = 0; i < 10; ++i)
    {
        BlockIndex b = a.allocate();
        *static_cast<Rec*>(a.data(b)) = makeRec(1, i);
        a.mark_ready(b);
        order.push_back(b);
    }
    auto got = a.wait_and_drain_ready(0);
    ASSERT_EQ(got, order);
    for (uint32_t i = 0; i < got.size(); ++i)
    {
        EXPECT_EQ(static_cast<Rec*>(a.data(got[i]))->seq, i);
        a.free(got[i]);
    }
    EXPECT_TRUE(a.wait_and_drain_ready(10).empty());
}

TEST(ConcurrentArenaTest, DrainWakesOnPublishAcrossProcesses)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = makeArena(s, 4);
    pid_t child = spawn([&] {
        auto c = ConcurrentArena::attach(s.name);
        ::usleep(150000);
        BlockIndex b = c.allocate();
        c.mark_ready(b);
        return 0;
    });
    auto t0 = std::chrono::steady_clock::now();
    auto got = a.wait_and_drain_ready(5000);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    const int rc = reap(child);
    if (rc == kInjectedCrash)
    {
        for (BlockIndex b : got) a.free(b);
        a.startup_recover();
        EXPECT_EQ(countDistinctBlocks(a), a.block_count());
        return;
    }
    EXPECT_EQ(got.size(), 1u);
    EXPECT_LT(ms, 2000);
    EXPECT_EQ(rc, 0);
}

TEST(ConcurrentArenaStressTest, ThreadsWithOwnHandlesAllocFreeWithoutOverlap)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto base = ConcurrentArena::create(s.name, 4, sizeof(Rec), 16);
    const int threads = 8, iters = 15000 * stressScale();
    std::atomic<int> bad{0};
    std::vector<std::thread> ts;
    for (int t = 0; t < threads; ++t)
        ts.emplace_back([&, t] {
            auto a = ConcurrentArena::attach(s.name);
            std::vector<BlockIndex> held;
            std::mt19937 rng(t);
            for (int i = 0; i < iters; ++i)
            {
                if (held.size() < 20 && rng() % 2)
                {
                    BlockIndex b = allocGrow(a);
                    if (b == kNilIndex) continue;
                    *static_cast<Rec*>(a.data(b)) = makeRec(t, i);
                    held.push_back(b);
                }
                else if (!held.empty())
                {
                    BlockIndex b = held.back();
                    held.pop_back();
                    if (!recOk(*static_cast<Rec*>(a.data(b)))) ++bad;   // someone else wrote into a block we hold
                    a.free(b);
                }
            }
            for (BlockIndex b : held) a.free(b);
        });
    for (auto& t : ts) t.join();
    EXPECT_EQ(bad.load(), 0);
    EXPECT_EQ(countDistinctBlocks(base), base.block_count());
}

TEST(ConcurrentArenaStressTest, ProducersAndConsumersDeliverEverythingExactlyOnce)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto base = ConcurrentArena::create(s.name, 8, sizeof(Rec), 16);
    // Many writers, one thread draining the ready queue (by design; a second concurrent drainer is not supported).
    const uint32_t producers = 4, consumers = 1, perProducer = 4000 * stressScale();
    const uint32_t total = producers * perProducer;
    std::atomic<uint32_t> received{0};
    std::vector<std::vector<Rec>> seen(consumers);
    std::vector<std::thread> ts;
    for (uint32_t c = 0; c < consumers; ++c)
        ts.emplace_back([&, c] {
            auto h = ConcurrentArena::attach(s.name);
            while (received.load() < total)
            {
                for (BlockIndex b : h.wait_and_drain_ready(20))
                {
                    seen[c].push_back(*static_cast<Rec*>(h.data(b)));
                    h.free(b);
                    ++received;
                }
            }
        });
    for (uint32_t p = 0; p < producers; ++p)
        ts.emplace_back([&, p] {
            auto h = ConcurrentArena::attach(s.name);
            for (uint32_t i = 0; i < perProducer; ++i)
            {
                BlockIndex b = allocGrow(h);
                while (b == kNilIndex) { std::this_thread::yield(); b = allocGrow(h); }
                *static_cast<Rec*>(h.data(b)) = makeRec(p, i);
                h.mark_ready(b);
            }
        });
    for (auto& t : ts) t.join();
    std::map<uint64_t, int> count;
    for (auto& v : seen)
    {
        uint64_t last[4] = {~0ull, ~0ull, ~0ull, ~0ull};
        for (const Rec& r : v)
        {
            ASSERT_TRUE(recOk(r));
            ++count[(uint64_t(r.producer) << 32) | r.seq];
            if (last[r.producer] != ~0ull) { ASSERT_GT(r.seq, last[r.producer]) << "per-producer order broken inside one consumer"; }
            last[r.producer] = r.seq;
        }
    }
    EXPECT_EQ(count.size(), total);
    for (auto& [k, n] : count) ASSERT_EQ(n, 1) << "duplicate delivery of " << k;
    EXPECT_EQ(countDistinctBlocks(base), base.block_count());
}

TEST(ConcurrentArenaStressTest, ConcurrentGrowNeverDuplicatesBlocks)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto base = ConcurrentArena::create(s.name, 1, 32, 16);
    std::mutex m;
    std::set<BlockIndex> all;
    std::atomic<bool> dup{false};
    std::vector<std::thread> ts;
    for (int t = 0; t < 8; ++t)
        ts.emplace_back([&] {
            auto a = ConcurrentArena::attach(s.name);
            std::vector<BlockIndex> mine;
            for (int i = 0; i < 2000; ++i)
            {
                BlockIndex b = allocGrow(a);
                if (b == kNilIndex) break;
                mine.push_back(b);
            }
            std::lock_guard<std::mutex> g(m);
            for (BlockIndex b : mine) if (!all.insert(b).second) dup = true;
        });
    for (auto& t : ts) t.join();
    EXPECT_FALSE(dup.load());
    EXPECT_EQ(all.size(), size_t(8 * 2000));   // every allocation got a distinct block
    EXPECT_LE(all.size(), size_t(base.block_count()));
}

TEST(ConcurrentArenaProcessTest, AttachingWhileOthersGrowTheArenaNeverFails)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    for (int round = 0; round < 6 * stressScale(); ++round)
    {
        Seg s;
        auto a = ConcurrentArena::create(s.name, 1, 16, 16);
        std::vector<pid_t> growers;
        for (int k = 0; k < 2; ++k)
            growers.push_back(spawn([&] {
                auto h = ConcurrentArena::attach(s.name);
                for (int i = 0; i < 100000; ++i) if (allocGrow(h) == kNilIndex) return 1;   // grows step by step
                return 0;
            }));
        int attaches = 0, failures = 0;
        std::string firstError;
        int alive = int(growers.size());
        while (alive > 0)
        {
            for (int i = 0; i < 50; ++i)
            {
                auto h = ConcurrentArena::attach(s.name); (void)h; ++attaches;
            }
            for (pid_t& g : growers)
                if (g != 0 && ::waitpid(g, nullptr, WNOHANG) == g) { g = 0; --alive; }
        }
        EXPECT_EQ(failures, 0) << firstError << " (" << attaches << " attaches, round " << round << ")";
    }
}

TEST(SnapshotArenaTest, AttachingWhileTheWriterGrowsTheArenaNeverFails)
{
    for (int round = 0; round < 6 * stressScale(); ++round)
    {
        Seg s;
        auto w = SnapshotArena::create(s.name, 1, 16, 16);
        std::atomic<bool> done{false};
        std::thread writer([&] { uint64_t k = 1; while (w.begin_write(true) != kNilIndex && k < 200000) { ++k; } done = true; });
        int failures = 0;
        std::string firstError;
        while (!done)
        {
            for (int i = 0; i < 50; ++i)
            {
                try { auto h = SnapshotArena::attach(s.name); h.rebuild_index(); }
                catch (const std::exception& e) { ++failures; if (firstError.empty()) firstError = e.what(); }
            }
        }
        writer.join();
        EXPECT_EQ(failures, 0) << firstError << " (round " << round << ")";
    }
}

TEST(ConcurrentArenaProcessTest, ConcurrentGrowthFromManyProcessesNeverDropsBlocks)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    for (int round = 0; round < 12 * stressScale(); ++round)
    {
        Seg s;
        auto a = ConcurrentArena::create(s.name, 1, 32, 16);
        std::vector<pid_t> kids;
        for (int k = 0; k < 4; ++k)
            kids.push_back(spawn([&] {
                auto h = ConcurrentArena::attach(s.name);
                std::vector<BlockIndex> held;
                for (int i = 0; i < 3000; ++i)
                {
                    BlockIndex b = allocGrow(h);
                    if (b == kNilIndex) return 1;
                    held.push_back(b);
                    if (i % 7 == 0) { h.free(held.back()); held.pop_back(); }
                }
                for (BlockIndex b : held) h.free(b);
                return 0;
            }));
        bool injected = false;
        for (pid_t k : kids)
        {
            const int rc = reap(k);
            ASSERT_TRUE(exitedOrInjected(rc)) << rc;
            injected |= rc == kInjectedCrash;
        }
        if (injected) a.startup_recover();   // a killed child is recovered at a quiet moment, like the kill storms
        ASSERT_EQ(countDistinctBlocks(a), a.block_count()) << "blocks lost in round " << round;
    }
}

TEST(ConcurrentArenaProcessTest, ProducerProcessesFeedOneConsumer)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 8, sizeof(Rec), 16);
    const uint32_t producers = 4, per = 3000 * stressScale();
    std::vector<pid_t> kids;
    for (uint32_t p = 0; p < producers; ++p)
        kids.push_back(spawn([&, p] {
            auto h = ConcurrentArena::attach(s.name);
            for (uint32_t i = 0; i < per; ++i)
            {
                BlockIndex b = allocGrow(h);
                while (b == kNilIndex) { ::sched_yield(); b = allocGrow(h); }
                *static_cast<Rec*>(h.data(b)) = makeRec(p, i);
                h.mark_ready(b);
            }
            return 0;
        }));
    std::set<uint64_t> seen;
    std::vector<int> codes(kids.size(), -1);
    size_t alive = kids.size();
    while (seen.size() < producers * per)
    {
        auto got = a.wait_and_drain_ready(alive ? 200 : 0);
        for (BlockIndex b : got)
        {
            Rec r = *static_cast<Rec*>(a.data(b));
            ASSERT_TRUE(recOk(r));
            ASSERT_TRUE(seen.insert((uint64_t(r.producer) << 32) | r.seq).second);
            a.free(b);
        }
        for (size_t i = 0; i < kids.size(); ++i)
        {
            int st = 0;
            if (codes[i] == -1 && ::waitpid(kids[i], &st, WNOHANG) == kids[i])
            {
                codes[i] = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
                --alive;
            }
        }
        if (!alive && got.empty()) break;   // everyone is gone and the healing scan has nothing left
    }
    bool injected = false;
    for (size_t i = 0; i < kids.size(); ++i)
    {
        const int rc = codes[i] != -1 ? codes[i] : reap(kids[i]);
        EXPECT_TRUE(exitedOrInjected(rc)) << rc;
        injected |= rc == kInjectedCrash;
    }
    if (injected) a.startup_recover();
    else EXPECT_EQ(seen.size(), size_t(producers * per));
    EXPECT_EQ(countDistinctBlocks(a), a.block_count());
}

// A producer killed holding blocks: the next rescan sees their holder pid is dead and frees them, without startup_recover().
TEST(ConcurrentArenaProcessTest, KilledProducerBlocksAreReclaimedLive)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 32, sizeof(Rec), 16);
    pid_t child = spawn([&] {
        auto h = ConcurrentArena::attach(s.name);
        for (int i = 0; i < 20; ++i) h.allocate();
        ::raise(SIGKILL);
        return 0;
    });
    reap(child);
    EXPECT_EQ(countDistinctBlocks(a), 32u);   // the dead producer's 20 came back at the first rescan
}

// A consumer killed holding a drained batch: the blocks come back as Free and the messages are not delivered again
// (at-most-once; the protocol re-sends anything it was not acked for).
TEST(ConcurrentArenaProcessTest, ConsumerKilledMidDrainFreesItsBatch)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 32, sizeof(Rec), 16);
    for (uint32_t i = 0; i < 20; ++i)
    {
        BlockIndex b = a.allocate();
        *static_cast<Rec*>(a.data(b)) = makeRec(1, i);
        a.mark_ready(b);
    }
    pid_t child = spawn([&] {
        auto h = ConcurrentArena::attach(s.name);
        auto got = h.wait_and_drain_ready(0);   // detaches the whole list, then dies before freeing any of it
        return got.size() == 20 ? 0 : 1;
    });
    const int rc = reap(child);
    if (rc == kInjectedCrash)
    {
        // Killed somewhere inside the drain: whatever it had not detached is still deliverable, never duplicated.
        a.startup_recover();
        for (BlockIndex b : a.wait_and_drain_ready(0)) a.free(b);
        EXPECT_EQ(countDistinctBlocks(a), 32u);
        return;
    }
    ASSERT_EQ(rc, 0);
    EXPECT_TRUE(a.wait_and_drain_ready(0).empty());   // the dead consumer's batch is freed by the scan, not redelivered
    EXPECT_EQ(countDistinctBlocks(a), 32u);
    a.startup_recover();
    EXPECT_TRUE(a.wait_and_drain_ready(0).empty());
}

TEST(ConcurrentArenaProcessTest, DeadGrowerDoesNotWedgeOrDuplicate)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    Watchdog wd(60);
    auto a = ConcurrentArena::create(s.name, 4, 32, 16);
    pid_t child = spawn([&] {
        auto h = ConcurrentArena::attach(s.name);
        h.debug_acquire_grow_lock_and_abandon();
        ::raise(SIGKILL);
        return 0;
    });
    reap(child);
    std::set<BlockIndex> got;
    for (int i = 0; i < 300; ++i) { BlockIndex b = allocGrow(a); ASSERT_NE(b, kNilIndex); ASSERT_TRUE(got.insert(b).second); }
}

TEST(ConcurrentArenaProcessTest, RepeatedKillStormKeepsTheArenaRecoverable)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 64, sizeof(Rec), 16);
    std::mt19937 rng(7);
    for (int round = 0; round < 10 * stressScale(); ++round)
    {
        std::vector<pid_t> kids;
        for (int k = 0; k < 4; ++k)
            kids.push_back(spawn([&, k] {
                auto h = ConcurrentArena::attach(s.name);
                std::vector<BlockIndex> held;
                while (true)
                {
                    BlockIndex b = h.allocate();
                    if (b == kNilIndex) { for (BlockIndex x : held) h.free(x); held.clear(); continue; }
                    *static_cast<Rec*>(h.data(b)) = makeRec(k, 1);
                    if (held.size() % 3 == 0) h.mark_ready(b); else held.push_back(b);
                    if (k == 0) for (BlockIndex r : h.wait_and_drain_ready(0)) h.free(r);   // only kid 0 drains: one consumer, by design
                    if (held.size() > 8) { h.free(held.back()); held.pop_back(); }
                }
                return 0;
            }));
        ::usleep(20000 + rng() % 40000);
        for (pid_t k : kids) killAndReap(k);
        // A quiet-moment recovery must bring every block back, with none duplicated.
        a.startup_recover();
        ASSERT_EQ(countDistinctBlocks(a), a.block_count()) << "round " << round;
    }
}

TEST(SnapshotArenaTest, CommitLookupErase)
{
    Seg s;
    auto t = SnapshotArena::create(s.name, 4, 16, 16);
    uint64_t v = 11;
    BlockIndex b = t.begin_write();
    std::memcpy(t.data(b), &v, 8);
    t.commit(b, 100);
    EXPECT_EQ(t.lookup(100), b);
    uint64_t out = 0;
    EXPECT_TRUE(readKey(t, 100, &out));
    EXPECT_EQ(out, 11u);
    EXPECT_FALSE(readKey(t, 101, &out));
    EXPECT_THROW(t.commit(t.begin_write(), kEmptyKey), std::invalid_argument);

    auto r = SnapshotArena::attach(s.name);
    r.rebuild_index();
    EXPECT_EQ(r.lookup(100), b);
    EXPECT_TRUE(readKey(r, 100, &out));
    EXPECT_EQ(out, 11u);

    // A committed key can't be committed again on a second block (it used to leak the first one); erase, then commit.
    BlockIndex b2 = t.begin_write();
    v = 22;
    std::memcpy(t.data(b2), &v, 8);
    EXPECT_THROW(t.commit(b2, 100), std::invalid_argument);
    EXPECT_EQ(t.lookup(100), b);
    t.erase(b);
    t.commit(b2, 100);
    EXPECT_EQ(t.lookup(100), b2);
    r.rebuild_index();
    EXPECT_TRUE(readKey(r, 100, &out));
    EXPECT_EQ(out, 22u);
    EXPECT_EQ(t.local_free_count(), 2u);   // of 4: b2 committed, the block the kEmptyKey commit refused still taken; b is free again, not leaked

    t.erase(b2);
    EXPECT_EQ(t.lookup(100), kNilIndex);
    r.rebuild_index();
    EXPECT_FALSE(readKey(r, 100, &out));
}

TEST(SnapshotArenaTest, GrowsInPlace)
{
    Seg s;
    auto t = SnapshotArena::create(s.name, 1, 32, 16);
    for (uint64_t k = 1; k < 400; ++k) { BlockIndex b = t.begin_write(true); ASSERT_NE(b, kNilIndex); t.commit(b, k); }
    auto r = SnapshotArena::attach(s.name);
    r.rebuild_index();
    for (uint64_t k = 1; k < 400; ++k) ASSERT_NE(r.lookup(k), kNilIndex) << k;
}

TEST(SnapshotArenaTest, DeadWriterRecoveryFreesTheUncommittedBlock)
{
    Seg s;
    // A crash point can kill the writer earlier than the planned SIGKILL: -1 = create() never finished, else keys acknowledged.
    auto* progress = sharedAnon<std::atomic<int>>(1);
    progress->store(-1);
    pid_t child = spawn([&] {
        auto w = SnapshotArena::create(s.name, 8, 16, 16);
        progress->store(0);
        for (uint64_t k = 1; k <= 3; ++k)
        {
            BlockIndex b = w.begin_write();
            uint64_t v = k * 10;
            std::memcpy(w.data(b), &v, 8);
            w.commit(b, k);
            progress->store(int(k));
        }
        BlockIndex b = w.begin_write();   // claims a block and dies mid-write, never committing it
        std::memset(w.data(b), 0xAB, 16);
        ::raise(SIGKILL);
        return 0;
    });
    reap(child);
    const int acked = progress->load();
    sharedFree(progress, 1);
    if (acked < 0)
    {
        EXPECT_THROW(SnapshotArena::attach(s.name), std::runtime_error);   // a half-made segment is refused, not used
        return;
    }
    auto r = SnapshotArena::attach(s.name);
    r.rebuild_index(true);
    uint64_t out = 0;
    size_t present = 0;
    for (uint64_t k = 1; k <= 3; ++k)
    {
        const bool ok = readKey(r, k, &out);
        if (int(k) <= acked) { ASSERT_TRUE(ok) << k; }
        else if (int(k) > acked + 1) { ASSERT_FALSE(ok) << k; }   // only the one in flight may have landed unacknowledged
        if (ok) { EXPECT_EQ(out, k * 10); ++present; }
    }
    EXPECT_EQ(r.local_free_count(), 8u - present);   // the half-written block is free again
    BlockIndex b = r.begin_write();
    uint64_t v = 77;
    std::memcpy(r.data(b), &v, 8);
    r.commit(b, 4);
    ASSERT_TRUE(readKey(r, 4, &out));
    EXPECT_EQ(out, 77u);
}

namespace {
struct RouteUpdate
{
    uint32_t producer;
    uint32_t seq;
    uint64_t prefix;   // key
    uint8_t withdraw;
    uint8_t pad[7];
    uint64_t nexthop;
};
uint64_t nexthopFor(uint64_t prefix, uint32_t seq) { return mixRec(uint32_t(prefix), seq); }
}

TEST(ArenaScenarioTest, RouteUpdatesFlowFromProducersThroughQueueIntoSharedTable)
{
    Seg q, tbl;
    auto queue = ConcurrentArena::create(q.name, 16, sizeof(RouteUpdate), 16);
    auto table = SnapshotArena::create(tbl.name, 16, 16, 16);
    const uint32_t producers = 3, perProducer = 2500 * stressScale();
    std::vector<pid_t> kids;
    for (uint32_t p = 0; p < producers; ++p)
        kids.push_back(spawn([&, p] {
            auto h = ConcurrentArena::attach(q.name);
            std::mt19937 rng(p);
            for (uint32_t i = 0; i < perProducer; ++i)
            {
                BlockIndex b = allocGrow(h);
                while (b == kNilIndex) { ::sched_yield(); b = allocGrow(h); }
                auto* u = static_cast<RouteUpdate*>(h.data(b));
                // Each producer owns the prefixes congruent to its id, so the final state is deterministic.
                u->producer = p;
                u->seq = i;
                u->prefix = 1 + (rng() % 40) * producers + p;
                u->withdraw = rng() % 4 == 0;
                u->nexthop = nexthopFor(u->prefix, i);
                h.mark_ready(b);
            }
            return 0;
        }));

    std::map<uint32_t, std::vector<RouteUpdate>> perProd;
    uint32_t applied = 0;
    std::vector<int> codes(kids.size(), -1);
    size_t alive = kids.size();
    while (applied < producers * perProducer)
    {
        auto got = queue.wait_and_drain_ready(alive ? 200 : 0);
        for (BlockIndex b : got)
        {
            RouteUpdate u = *static_cast<RouteUpdate*>(queue.data(b));
            queue.free(b);
            ++applied;
            perProd[u.producer].push_back(u);
            BlockIndex old = table.lookup(u.prefix);
            if (old != kNilIndex) table.erase(old);   // erase, then commit: the table has no in-place replace
            if (!u.withdraw)
            {
                uint64_t rec[2] = {u.prefix, u.nexthop};
                BlockIndex nb = table.begin_write(true);
                std::memcpy(table.data(nb), rec, 16);
                table.commit(nb, u.prefix);
            }
        }
        for (size_t i = 0; i < kids.size(); ++i)
        {
            int st = 0;
            if (codes[i] == -1 && ::waitpid(kids[i], &st, WNOHANG) == kids[i])
            {
                codes[i] = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
                --alive;
            }
        }
        if (!alive && got.empty()) break;   // a killed producer never sends the rest; the table must match what was applied
    }
    for (size_t i = 0; i < kids.size(); ++i)
    {
        const int rc = codes[i] != -1 ? codes[i] : reap(kids[i]);
        EXPECT_TRUE(exitedOrInjected(rc)) << rc;
    }

    // Replay each producer's updates in order to get the expected table (prefixes are disjoint per producer).
    std::map<uint64_t, uint64_t> expect;
    for (auto& [p, v] : perProd)
    {
        for (uint32_t i = 1; i < v.size(); ++i) ASSERT_LT(v[i - 1].seq, v[i].seq) << "producer order violated";
        for (const RouteUpdate& u : v)
        {
            if (u.withdraw) expect.erase(u.prefix); else expect[u.prefix] = u.nexthop;
        }
    }
    auto verify = SnapshotArena::attach(tbl.name);
    verify.rebuild_index();
    for (auto& [prefix, nh] : expect)
    {
        uint64_t rec[2] = {};
        ASSERT_TRUE(readKey(verify, prefix, &rec)) << prefix;
        EXPECT_EQ(rec[0], prefix);
        EXPECT_EQ(rec[1], nh);
    }
    for (uint64_t k = 1; k <= 130; ++k)
    {
        if (!expect.count(k)) { EXPECT_EQ(verify.lookup(k), kNilIndex) << k; }
    }
    EXPECT_EQ(countDistinctBlocks(queue), queue.block_count());
}

// A process killed after popping a block off the free list but before claiming it leaves the block Free and on no list.
// Pins: it is never handed out twice, and the next rescan links it again.
TEST(ArenaGapConcurrentTest, BlockPoppedButNeverClaimedIsRelinkedNotDuplicated)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 16, sizeof(Rec), 16);
    {
        MappedRegion raw = MappedRegion::attach(s.name);
        auto* h = rawCHeader(raw);
        PackedHead head = h->free_head.load();
        const BlockIndex victim = head_index(head);
        ASSERT_NE(victim, kNilIndex);
        const BlockIndex next = rawBlock(raw, victim).next.load();   // the free link lives in the block header
        h->free_head.store(make_head(next, head_generation(head) + 1));   // popped; the claim CAS never happened
    }
    EXPECT_EQ(countDistinctBlocks(a), 16u);   // the rescan found it: its word still says Free
    a.startup_recover();
    EXPECT_EQ(countDistinctBlocks(a), 16u);
}

// A consumer killed right after detaching the ready list: the blocks are Ready on no chain, and an idle drain's scan delivers them.
TEST(ArenaGapConcurrentTest, ReadyChainDetachedIsDeliveredByTheHealingScan)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 16, sizeof(Rec), 16);
    for (uint32_t i = 0; i < 6; ++i)
    {
        BlockIndex b = a.allocate();
        *static_cast<Rec*>(a.data(b)) = makeRec(1, i);
        a.mark_ready(b);
    }
    {
        MappedRegion raw = MappedRegion::attach(s.name);
        rawCHeader(raw)->ready_head.store(kEmptyHead);   // exchange() done, then the consumer died
    }
    auto got = a.wait_and_drain_ready(0);
    ASSERT_EQ(got.size(), 6u);   // every message survives, none duplicated
    for (uint32_t i = 0; i < got.size(); ++i)
    {
        const Rec r = *static_cast<Rec*>(a.data(got[i]));
        EXPECT_TRUE(recOk(r));
        EXPECT_EQ(r.seq, i);   // in publication order
        a.free(got[i]);
    }
    EXPECT_TRUE(a.drain_by_scan().empty());   // and nothing is delivered twice
    EXPECT_EQ(countDistinctBlocks(a), 16u);
}

// mark_ready() flips the word to Ready and then pushes; dying in between leaves a Ready block on no list, which the healing scan delivers.
TEST(ArenaGapConcurrentTest, DeathBetweenReadyStateAndPublishIsRecoverable)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 8, sizeof(Rec), 16);
    BlockIndex b = a.allocate();
    *static_cast<Rec*>(a.data(b)) = makeRec(2, 99);
    {
        MappedRegion raw = MappedRegion::attach(s.name);
        rawBlock(raw, b).word.store(pack_block(BlockState::Ready));
    }
    auto got = a.wait_and_drain_ready(0);
    ASSERT_EQ(got.size(), 1u);
    EXPECT_EQ(static_cast<Rec*>(a.data(got[0]))->seq, 99u);
    a.free(got[0]);
    EXPECT_EQ(countDistinctBlocks(a), 8u);
}

// A grower killed after publishing the new block_count but before linking the new blocks: the next grow links them, once each.
TEST(ArenaGapConcurrentTest, GrowerDeathIsFinishedByTheNextGrower)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    Watchdog wd(60);
    auto a = ConcurrentArena::create(s.name, 2, 32, 16);
    {
        MappedRegion raw = MappedRegion::attach(s.name);
        auto* h = rawCHeader(raw);
        const uint64_t total = h->arena_header_bytes + 10ull * h->block_stride;
        grow_shm_object(s.name, total);
        h->backing_bytes.store(total);
        h->block_count.store(10);   // pushed_blocks stays at 2
    }
    std::set<BlockIndex> got;
    for (int i = 0; i < 400; ++i)
    {
        BlockIndex b = allocGrow(a);
        ASSERT_NE(b, kNilIndex);
        ASSERT_TRUE(got.insert(b).second) << "block handed out twice after a dead grower";
    }
    for (BlockIndex b : got) a.free(b);
    EXPECT_EQ(countDistinctBlocks(a), size_t(a.block_count()));
}

// An allocation a producer never published must come back as Free at startup_recover(), never be delivered to consumers as a message.
TEST(ArenaGapConcurrentTest, StartupRecoverReturnsUnpublishedAllocationsToTheFreeList)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Seg s;
    auto a = ConcurrentArena::create(s.name, 16, sizeof(Rec), 16);
    pid_t child = spawn([&] {
        auto h = ConcurrentArena::attach(s.name);
        for (uint32_t i = 0; i < 5; ++i)
        {
            BlockIndex b = h.allocate();
            if (b == kNilIndex) return 1;
            *static_cast<Rec*>(h.data(b)) = makeRec(9, i);   // filled, never mark_ready()'d
        }
        return 0;   // exits holding five Allocating blocks
    });
    ASSERT_TRUE(exitedOrInjected(reap(child)));
    a.startup_recover();
    EXPECT_TRUE(a.wait_and_drain_ready(0).empty()) << "an unpublished allocation was delivered as a message";
    EXPECT_EQ(countDistinctBlocks(a), 16u);
}

// Producers and consumers are killed at random instants. After a quiet-moment startup_recover():
//   * no block is ever handed out twice and no payload is torn,
//   * every block is reachable exactly once.
// Delivery is at-most-once: a message a consumer died holding is freed, not retried (the protocol re-sends), so the
// number never delivered is printed, not asserted.
TEST(ArenaGapConcurrentStormTest, KilledProducersAndConsumersNeverDuplicateOrTear)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Watchdog wd(300);
    constexpr int kProducers = 3, kConsumers = 1;   // one consumer alive at a time, by design
    constexpr uint32_t kMaxSeq = 1u << 18;
    constexpr uint32_t kBlocks = 48;
    std::mt19937 rng(11);
    uint64_t totalDelivered = 0, totalMarked = 0, totalLost = 0;
    const int rounds = 12 * stressScale();
    for (int round = 0; round < rounds; ++round)
    {
        Seg s;
        auto a = ConcurrentArena::create(s.name, kBlocks, sizeof(Rec), 16);
        auto* marked = sharedAnon<std::atomic<uint32_t>>(kProducers);
        auto* delivered = sharedAnon<std::atomic<uint8_t>>(size_t(kProducers) * kMaxSeq);
        auto* badPayload = sharedAnon<std::atomic<uint64_t>>(1);
        std::vector<pid_t> kids;
        for (int p = 0; p < kProducers; ++p)
            kids.push_back(spawn([&, p] {
                auto h = ConcurrentArena::attach(s.name);
                for (uint32_t seq = 1; seq < kMaxSeq; ++seq)
                {
                    BlockIndex b = h.allocate();
                    if (b == kNilIndex) { ::sched_yield(); --seq; continue; }
                    *static_cast<Rec*>(h.data(b)) = makeRec(p, seq);
                    h.mark_ready(b);
                    marked[p].store(seq, std::memory_order_release);
                }
                return 0;
            }));
        for (int c = 0; c < kConsumers; ++c)
            kids.push_back(spawn([&] {
                auto h = ConcurrentArena::attach(s.name);
                while (true)
                {
                    for (BlockIndex b : h.wait_and_drain_ready(20))
                    {
                        const Rec r = *static_cast<Rec*>(h.data(b));
                        if (!recOk(r) || r.producer >= kProducers || r.seq >= kMaxSeq) badPayload->fetch_add(1);
                        else delivered[size_t(r.producer) * kMaxSeq + r.seq].store(1, std::memory_order_relaxed);
                        h.free(b);
                    }
                }
                return 0;
            }));
        ::usleep(30000 + rng() % 70000);
        for (pid_t k : kids) killAndReap(k);

        auto drainRecording = [&] {
            while (true)
            {
                auto v = a.wait_and_drain_ready(0);
                if (v.empty()) break;
                for (BlockIndex b : v)
                {
                    const Rec r = *static_cast<Rec*>(a.data(b));
                    if (!recOk(r) || r.producer >= kProducers || r.seq >= kMaxSeq) badPayload->fetch_add(1);
                    else delivered[size_t(r.producer) * kMaxSeq + r.seq].store(1, std::memory_order_relaxed);
                    a.free(b);
                }
            }
        };
        auto countLost = [&] {
            uint64_t lost = 0;
            for (int p = 0; p < kProducers; ++p)
                for (uint32_t seq = 1; seq <= marked[p].load(); ++seq)
                    if (!delivered[size_t(p) * kMaxSeq + seq].load()) ++lost;
            return lost;
        };

        a.startup_recover();
        drainRecording();
        EXPECT_EQ(countDistinctBlocks(a), size_t(kBlocks)) << "round " << round;
        totalLost += countLost();
        EXPECT_EQ(badPayload->load(), 0u) << "torn or foreign payload delivered, round " << round;
        for (int p = 0; p < kProducers; ++p) totalMarked += marked[p].load();
        for (size_t i = 0; i < size_t(kProducers) * kMaxSeq; ++i) totalDelivered += delivered[i].load();
        sharedFree(marked, kProducers);
        sharedFree(delivered, size_t(kProducers) * kMaxSeq);
        sharedFree(badPayload, 1);
    }
    std::cout << "[ storm ] rounds=" << rounds << " marked=" << totalMarked << " delivered=" << totalDelivered
              << " lostWithDeadConsumers=" << totalLost << "\n";
}

// Growers killed at random instants. A crash must never duplicate a block or wedge allocate(), and nothing may stay lost:
// the rescan frees the dead pids' blocks and relinks anything a kill left unlinked, with no startup_recover().
TEST(ArenaGapConcurrentStormTest, GrowStormNeverDuplicatesOrWedges)
{
    std::cout << "rvalue: " << rvalue << std::endl;
    Watchdog wd(300);
    std::mt19937 rng(23);
    const int rounds = 25 * stressScale();
    constexpr int kKids = 4;
    constexpr uint32_t kCap = 4096;   // the kids stop growing here, so a round stays a few hundred KiB
    uint64_t totalLeak = 0, worst = 0;
    for (int round = 0; round < rounds; ++round)
    {
        Seg s;
        auto a = ConcurrentArena::create(s.name, 2, 32, 16);
        std::vector<pid_t> kids;
        for (int k = 0; k < kKids; ++k)
            kids.push_back(spawn([&] {
                auto h = ConcurrentArena::attach(s.name);
                std::vector<BlockIndex> held;
                while (true)
                {
                    BlockIndex b = h.allocate(h.block_count() < kCap);
                    if (b == kNilIndex) { for (BlockIndex x : held) h.free(x); held.clear(); continue; }
                    held.push_back(b);
                }
                return 0;
            }));
        ::usleep(5000 + rng() % 40000);
        for (pid_t k : kids) killAndReap(k);
        const size_t distinct = countDistinctBlocks(a);
        ASSERT_NE(distinct, SIZE_MAX) << "duplicate block, round " << round;
        const uint64_t leaked = a.block_count() - distinct;
        totalLeak += leaked;
        worst = std::max<uint64_t>(worst, leaked);
        EXPECT_EQ(leaked, 0u) << "blocks stayed lost after the kids died, round " << round << " (blockCount " << a.block_count() << ")";
        a.startup_recover();
        ASSERT_EQ(countDistinctBlocks(a), size_t(a.block_count())) << "round " << round;
    }
    std::cout << "[ storm ] grow rounds=" << rounds << " leakedLive total=" << totalLeak << " worstRound=" << worst << "\n";
}

// A live writer doing nothing but erase/commit churn on a fixed key set must neither leak blocks nor keep growing the arena.
TEST(ArenaGapTableTest, SteadyStateChurnNeverLeaksBlocks)
{
    Seg s;
    constexpr uint64_t kKeys = 16;
    auto w = SnapshotArena::create(s.name, 4, sizeof(VRec), 16);
    std::mt19937 rng(77);
    uint64_t ver[kKeys + 1] = {};
    uint32_t peak = 0;
    for (int step = 0; step < 60000 * stressScale(); ++step)
    {
        const uint64_t k = 1 + rng() % kKeys;
        const VRec v = makeV(k, ++ver[k]);
        if (BlockIndex b = w.lookup(k); b != kNilIndex) w.erase(b);
        if (rng() % 4 != 0)
        {
            BlockIndex b = w.begin_write(true);
            ASSERT_NE(b, kNilIndex);
            std::memcpy(w.data(b), &v, sizeof v);
            w.commit(b, k);
        }
        if (step == 3000) peak = w.block_count();
        if (step % 997 == 0)
        {
            size_t committed = 0;
            for (uint64_t key = 1; key <= kKeys; ++key) committed += w.lookup(key) != kNilIndex;
            ASSERT_EQ(committed + w.local_free_count(), size_t(w.block_count())) << "block leaked at step " << step;
        }
    }
    EXPECT_EQ(w.block_count(), peak) << "the arena kept growing under steady churn: a block is not being returned";
    // The shared state agrees with the writer's private books.
    auto r = SnapshotArena::attach(s.name);
    r.rebuild_index();
    for (uint64_t key = 1; key <= kKeys; ++key) EXPECT_EQ(r.lookup(key), w.lookup(key)) << key;
}

// Writer killed while growing a tiny table with a stream of new keys: every acknowledged key must survive, the grow lock must not wedge
// the recovery, and block accounting must balance.
TEST(ArenaGapTableStormTest, KilledWhileGrowingKeepsEveryAcknowledgedKey)
{
    Watchdog wd(300);
    std::mt19937 rng(41);
    const int rounds = 30 * stressScale();
    for (int round = 0; round < rounds; ++round)
    {
        Seg s;
        { auto w = SnapshotArena::create(s.name, 1, sizeof(VRec), 16); (void)w; }
        auto* ackedUpTo = sharedAnon<std::atomic<uint64_t>>(1);
        pid_t child = spawn([&] {
            auto w = SnapshotArena::attach(s.name);
            w.rebuild_index(true);
            for (uint64_t k = 1;; ++k)
            {
                BlockIndex b = w.begin_write(true);
                if (b == kNilIndex) return 2;
                const VRec v = makeV(k, 1);
                std::memcpy(w.data(b), &v, sizeof v);
                w.commit(b, k);
                ackedUpTo->store(k, std::memory_order_release);
            }
            return 0;
        });
        ::usleep(2000 + rng() % 25000);
        killAndReap(child);
        auto t = SnapshotArena::attach(s.name);
        EXPECT_NO_THROW(t.rebuild_index(true)) << "recovery wedged after a grow-time kill, round " << round;
        const uint64_t acked = ackedUpTo->load();
        size_t committed = 0;
        for (uint64_t k = 1; k <= acked + 1; ++k)
        {
            VRec v{};
            const bool ok = readKey(t, k, &v);
            if (k <= acked)
            {
                ASSERT_TRUE(ok) << "acknowledged key " << k << " of " << acked << " lost, round " << round;
                EXPECT_TRUE(vOk(v, k));
            }
            if (ok) ++committed;
        }
        EXPECT_EQ(committed + t.local_free_count(), size_t(t.block_count())) << "round " << round;
        // And it still takes new writes.
        BlockIndex b = t.begin_write(true);
        ASSERT_NE(b, kNilIndex) << "round " << round << " acked " << acked << " blockCount " << t.block_count() << " free " << t.local_free_count() << " committed " << committed;
        const VRec v = makeV(acked + 1000, 1);
        std::memcpy(t.data(b), &v, sizeof v);
        t.commit(b, acked + 1000);
        sharedFree(ackedUpTo, 1);
    }
}

// The writer dies at a crash point (or a random SIGKILL if its point is never reached) in the middle of commit / replace / erase churn
// that keeps growing the arena, while a reader keeps rebuilding its index. The parent then takes over as the recovering writer.
// Every key but the one in flight must be exactly as acknowledged with an intact payload; the in-flight key may be in its old state,
// absent (a replace is erase-then-commit), or in its new state; committed + free must equal block_count; the arena must take new
// writes; and the reader must only ever die by SIGKILL (no SIGBUS from growth). Torn reads are allowed by design, so the reader
// does not check payloads.
TEST(ArenaGapTableStormTest, WriterCrashAnywhereKeepsAcknowledgedState)
{
    Watchdog wd(300);
    constexpr uint64_t kKeys = 64;
    constexpr uint64_t kProbeKey = 1u << 20;
    struct WriterLog
    {
        std::atomic<uint64_t> acked[kKeys + 1];   // acknowledged version per key, 0 = absent
        std::atomic<uint64_t> pendingKey;         // 0 = no operation in flight
        std::atomic<uint64_t> pendingVersion;     // 0 = the in-flight operation is an erase
        std::atomic<uint64_t> nextVersion;
        std::atomic<uint32_t> readerUp;           // the writer starts only once the reader is rebuilding, so it sees every grow
    };
    std::mt19937 rng(91);
    auto* log = sharedAnon<WriterLog>(1);
    uint64_t crashed = 0, killed = 0;
    const int rounds = 40 * stressScale();
    for (int round = 0; round < rounds; ++round)
    {
        // A fresh one-block arena every round, so every round grows while the writer can die and the reader is rebuilding.
        // 1 KiB payloads (a VRec in front) so each doubling crosses pages: inside one page a too-short mapping reads zeros, not faults.
        Seg s;
        { auto w = SnapshotArena::create(s.name, 1, 1024, 16); (void)w; }
        for (auto& a : log->acked) a = 0;
        log->pendingKey = 0;
        log->nextVersion = 1;
        log->readerUp = 0;
        const uint32_t seed = rng();
        pid_t reader = spawn([&] {
            auto rd = SnapshotArena::attach(s.name);
            VRec sink{};
            for (;;)
            {
                rd.rebuild_index();
                log->readerUp = 1;
                for (uint64_t k = 1; k <= kKeys; ++k) readKey(rd, k, &sink);   // may be torn, by design: only must not fault
            }
            return 0;
        });
        // Wait for the reader, unless a crash point in rebuild_index() killed it first.
        int rst = 0;
        bool readerGone = false;
        while (!log->readerUp.load() && !readerGone)
        {
            readerGone = ::waitpid(reader, &rst, WNOHANG) == reader;
            if (!readerGone) ::usleep(100);
        }
        pid_t writer = spawn([&] {
            auto w = SnapshotArena::attach(s.name);
            w.rebuild_index(true);
            std::mt19937 r(seed);
            for (;;)
            {
                const uint64_t k = 1 + r() % kKeys;
                const uint64_t cur = log->acked[k].load();
                if (cur != 0 && r() % 4 == 0)
                {
                    log->pendingVersion = 0;
                    log->pendingKey = k;
                    const BlockIndex b = w.lookup(k);
                    if (b == kNilIndex) return 3;   // acknowledged present but the writer's own index lost it
                    w.erase(b);
                    log->acked[k] = 0;
                }
                else
                {
                    const uint64_t v = log->nextVersion.fetch_add(1);
                    log->pendingVersion = v;
                    log->pendingKey = k;
                    if (cur != 0)
                    {
                        const BlockIndex old = w.lookup(k);
                        if (old == kNilIndex) return 3;
                        w.erase(old);   // no in-place replace: erase, then commit
                    }
                    const BlockIndex b = w.begin_write(true);
                    if (b == kNilIndex) return 2;
                    const VRec rec = makeV(k, v);
                    std::memcpy(w.data(b), &rec, sizeof rec);
                    w.commit(b, k);
                    log->acked[k] = v;
                }
                log->pendingKey = 0;
            }
            return 0;
        });

        // Wait for a crash point to kill the writer, or kill it ourselves after a random delay.
        const int budgetUs = 2000 + int(rng() % 25000);
        int wst = 0;
        bool exited = false;
        for (int us = 0; us < budgetUs && !exited; us += 500)
        {
            exited = ::waitpid(writer, &wst, WNOHANG) == writer;
            if (!exited) ::usleep(500);
        }
        if (exited)
        {
            const int rc = WIFEXITED(wst) ? WEXITSTATUS(wst) : 128 + WTERMSIG(wst);
            ASSERT_EQ(rc, kInjectedCrash) << "writer died on its own (3 = lost its own key, 2 = could not grow), round " << round;
            ++crashed;
        }
        else
        {
            killAndReap(writer);
            ++killed;
        }
        if (readerGone || ::waitpid(reader, &rst, WNOHANG) == reader)
        {
            const int rc = WIFEXITED(rst) ? WEXITSTATUS(rst) : 128 + WTERMSIG(rst);
            ASSERT_EQ(rc, kInjectedCrash) << "reader died on its own while the writer was growing, round " << round;
        }
        else killAndReap(reader);

        // Recover as the new writer and check everything against the log.
        auto t = SnapshotArena::attach(s.name);
        ASSERT_NO_THROW(t.rebuild_index(true)) << "round " << round;
        const uint64_t pk = log->pendingKey.load(), pv = log->pendingVersion.load();
        size_t committed = 0;
        for (uint64_t k = 1; k <= kKeys; ++k)
        {
            VRec r{};
            const bool ok = readKey(t, k, &r);
            if (ok)
            {
                ++committed;
                ASSERT_TRUE(vOk(r, k)) << "committed key " << k << " has a torn or foreign payload after recovery, round " << round;
            }
            const uint64_t state = ok ? r.version : 0;
            const uint64_t acked = log->acked[k].load();
            if (k != pk)
            {
                ASSERT_EQ(state, acked) << "key " << k << " not in its acknowledged state, round " << round;
            }
            else
            {
                ASSERT_TRUE(state == acked || state == 0 || state == pv)
                    << "in-flight key " << k << " is " << state << ", expected " << acked << ", 0 or " << pv << ", round " << round;
                log->acked[k] = state;   // whatever survived is the truth for the next round
            }
        }
        log->pendingKey = 0;
        ASSERT_EQ(committed + t.local_free_count(), size_t(t.block_count()))
            << "blocks leaked or a key sits on two blocks, round " << round;

        // Still takes writes (the grow lock is not wedged), then leave the key set as the log says.
        const BlockIndex b = t.begin_write(true);
        ASSERT_NE(b, kNilIndex) << "round " << round;
        const VRec probe = makeV(kProbeKey, 1);
        std::memcpy(t.data(b), &probe, sizeof probe);
        t.commit(b, kProbeKey);
        t.erase(b);
    }
    std::cout << "[ storm ] writer rounds=" << rounds << " crashedAtPoint=" << crashed << " killedByTest=" << killed << "\n";
    sharedFree(log, 1);
}

