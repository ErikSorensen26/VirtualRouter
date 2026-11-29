/**
 * @file ConcurrentArena.hpp
 * @brief Lock-free multi-process shared-memory arena of fixed-size blocks with a free list and a ready queue.
 * @ingroup MEMORY
 */

#ifndef CONCURRENT_ARENA_HPP
#define CONCURRENT_ARENA_HPP

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "memory/FutexUtils.hpp"
#include "ShmCommon.hpp"

namespace memory::shm
{
enum class BlockState : uint8_t { FREE = 0, ALLOCATING = 1, READY = 2, PROCESSING = 3 };

inline constexpr uint64_t kConcurrentArenaMagic = 0x324E455241434F43ull;

inline constexpr std::chrono::milliseconds kHealInterval{100};

inline constexpr uint32_t packBlock(BlockState s, uint32_t pid = 0) noexcept
{
    return static_cast<uint32_t>(s) | (pid << 8);
}

inline constexpr BlockState blockState(uint32_t w) noexcept
{
    return static_cast<BlockState>(w & 0xFF);
}

inline constexpr uint32_t blockPid(uint32_t w) noexcept
{
    return w >> 8;
}

inline constexpr uint32_t kFreeWord = 0;
inline constexpr uint32_t kReadyWord = packBlock(BlockState::READY);

struct ConcurrentBlockHeader
{
    std::atomic<uint32_t> word{kFreeWord};
    std::atomic<uint32_t> next{kNilIndex};
    std::atomic<uint32_t> stamp{0};
    uint32_t reserved = 0;
};
static_assert(sizeof(ConcurrentBlockHeader) == 16, "unexpected padding in ConcurrentBlockHeader");

struct ConcurrentArenaHeader
{
    std::atomic<uint64_t> magic{0};
    std::atomic<PackedHead> freeHead{kEmptyHead};
    std::atomic<PackedHead> readyHead{kEmptyHead};
    std::atomic<uint32_t> readySignal{0};
    std::atomic<uint32_t> readyWaiters{0};
    std::atomic<uint32_t> blockCount{0};
    std::atomic<uint32_t> publishSeq{0};
    std::atomic<uint64_t> backingBytes{0};
    GrowLock growLock;
    uint32_t blockPayloadSize = 0;
    uint32_t blockStride = 0;
    uint32_t blockHeaderBytes = 0;
    uint32_t arenaHeaderBytes = 0;
};

class ConcurrentArena
{
public:
    ConcurrentArena(const ConcurrentArena&) = delete;
    ConcurrentArena& operator=(const ConcurrentArena&) = delete;
    ConcurrentArena(ConcurrentArena&&) = default;
    ConcurrentArena& operator=(ConcurrentArena&&) = default;

    static ConcurrentArena create(const std::string& name, uint32_t initBlockCount, size_t payloadSize, size_t payloadAlignment = 16)
    {
        const size_t align = checkAlignment(payloadSize, payloadAlignment, "ConcurrentArena::create");
        const size_t headerBytes = alignUp(sizeof(ConcurrentBlockHeader), align);
        const size_t stride = headerBytes + alignUp(payloadSize, align);
        const size_t arenaHeaderBytes = alignUp(sizeof(ConcurrentArenaHeader), align);
        const size_t totalBytes = arenaHeaderBytes + static_cast<size_t>(initBlockCount) * stride;
        checkRegionFitsIn32BitOffset(totalBytes, "ConcurrentArena::create");

        MappedRegion region = MappedRegion::create(name, totalBytes);
        ConcurrentArena arena(name, std::move(region), headerBytes, arenaHeaderBytes, stride);
        arena.header->blockPayloadSize = static_cast<uint32_t>(payloadSize);
        arena.header->blockStride = static_cast<uint32_t>(stride);
        arena.header->blockHeaderBytes = static_cast<uint32_t>(headerBytes);
        arena.header->arenaHeaderBytes = static_cast<uint32_t>(arenaHeaderBytes);
        arena.header->backingBytes.store(totalBytes, std::memory_order_relaxed);
        arena.header->blockCount.store(initBlockCount, std::memory_order_relaxed);
        arena.startupRecover();
        arena.header->magic.store(kConcurrentArenaMagic, std::memory_order_release);
        return arena;
    }

    static ConcurrentArena attach(const std::string& name)
    {
        MappedRegion region = MappedRegion::attach(name);
        if (region.size() < sizeof(ConcurrentArenaHeader))
        {
            throw std::runtime_error("ConcurrentArena::attach: segment '" + name + "' is smaller than one header; wrong name or not created yet");
        }
        auto* header = reinterpret_cast<ConcurrentArenaHeader*>(region.data());
        if (header->magic.load(std::memory_order_acquire) != kConcurrentArenaMagic)
        {
            throw std::runtime_error("ConcurrentArena::attach: segment '" + name + "' is not a ConcurrentArena, or create() didn't finish");
        }
        const size_t headerBytes = header->blockHeaderBytes;
        const size_t arenaHeaderBytes = header->arenaHeaderBytes;
        const size_t stride = header->blockStride;
        if (headerBytes == 0 || arenaHeaderBytes == 0 || stride == 0)
        {
            throw std::runtime_error("ConcurrentArena::attach: segment '" + name + "' has an uninitialized header; wrong name or create() didn't finish");
        }
        return ConcurrentArena(name, std::move(region), headerBytes, arenaHeaderBytes, stride);
    }

    BlockIndex allocate(bool autoGrow = false)
    {
        ensureMapped();
        while (true)
        {
            BlockIndex idx = popFree();
            if (idx != kNilIndex) return idx;
            if (!refill(autoGrow)) return kNilIndex;
        }
    }

    void markReady(BlockIndex idx)
    {
        ensureMapped();
        ConcurrentBlockHeader& h = headerFor(idx);
        h.stamp.store(header->publishSeq.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        h.word.store(kReadyWord, std::memory_order_release);
        PackedHead oldHead = header->readyHead.load(std::memory_order_acquire);
        while (true)
        {
            h.next.store(headIndex(oldHead), std::memory_order_release);
            PackedHead newHead = makeHead(idx, headGeneration(oldHead) + 1);
            if (header->readyHead.compare_exchange_weak(oldHead, newHead, std::memory_order_acq_rel,
                                                        std::memory_order_acquire))
            {
                break;
            }
        }
        header->readySignal.fetch_add(1, std::memory_order_seq_cst);
        if (header->readyWaiters.load(std::memory_order_seq_cst) != 0)
        {
            utils::futexWake(header->readySignal, 1);
        }
    }

    std::vector<BlockIndex> waitAndDrainReady(int timeoutMs = -1)
    {
        ensureMapped();
        using Clock = std::chrono::steady_clock;
        const bool bounded = timeoutMs >= 0;
        const auto deadline = bounded ? Clock::now() + std::chrono::milliseconds(timeoutMs) : Clock::time_point{};

        while (true)
        {
            if (headIndex(header->readyHead.load(std::memory_order_acquire)) != kNilIndex)
            {
                PackedHead drained = header->readyHead.exchange(kEmptyHead, std::memory_order_acq_rel);
                std::vector<BlockIndex> out = claimChain(headIndex(drained));
                if (!out.empty()) return out;
                continue;
            }
            const auto now = Clock::now();
            if (now - lastHeal >= kHealInterval)
            {
                std::vector<BlockIndex> out = drainByScan();
                if (!out.empty()) return out;
            }
            if (timeoutMs == 0) return {};
            int waitBudgetMs = static_cast<int>(kHealInterval.count());
            if (bounded)
            {
                auto remaining = deadline - Clock::now();
                if (remaining <= std::chrono::milliseconds(0)) return {};
                waitBudgetMs = std::min<int>(waitBudgetMs, static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count()));
            }
            header->readyWaiters.fetch_add(1, std::memory_order_seq_cst);
            uint32_t signalBefore = header->readySignal.load(std::memory_order_seq_cst);
            if (headIndex(header->readyHead.load(std::memory_order_seq_cst)) == kNilIndex)
            {
                utils::futexWait(header->readySignal, signalBefore, waitBudgetMs);
            }
            header->readyWaiters.fetch_sub(1, std::memory_order_seq_cst);
        }
    }

    std::vector<BlockIndex> drainByScan()
    {
        lastHeal = std::chrono::steady_clock::now();
        const uint32_t n = header->blockCount.load(std::memory_order_acquire);
        ensureMapped();
        const uint32_t me = packBlock(BlockState::PROCESSING, selfPid());
        uint32_t pids[8];
        bool dead[8];
        unsigned used = 0;
        std::vector<BlockIndex> out;
        BlockIndex off = static_cast<BlockIndex>(arenaHeaderBytes);
        for (uint32_t i = 0; i < n; ++i, off += static_cast<BlockIndex>(stride))
        {
            std::atomic<uint32_t>& word = headerFor(off).word;
            uint32_t w = word.load(std::memory_order_acquire);
            if (w == kReadyWord)
            {
                if (word.compare_exchange_strong(w, me, std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    out.push_back(off);
                }
            }
            else if (heldByDead(w, pids, dead, used))
            {
                word.compare_exchange_strong(w, kFreeWord, std::memory_order_acq_rel, std::memory_order_acquire);
            }
        }
        sortByStamp(out);
        return out;
    }

    void free(BlockIndex idx)
    {
        ensureMapped();
        headerFor(idx).word.store(kFreeWord, std::memory_order_release);
    }

    void* data(BlockIndex idx) noexcept
    {
        ensureMapped();
        return payloadPtr(idx);
    }

    const void* data(BlockIndex idx) const noexcept
    {
        const_cast<ConcurrentArena*>(this)->ensureMapped();
        return payloadPtr(idx);
    }

    size_t payloadSize() const noexcept
    {
        return header->blockPayloadSize;
    }

    uint32_t blockCount() const noexcept
    {
        return header->blockCount.load(std::memory_order_acquire);
    }

    void debugAcquireGrowLockAndAbandon()
    {
        ensureMapped();
        header->growLock.acquire();
    }

    void reserve(uint32_t targetBlockCount)
    {
        ensureMapped();
        size_t newTotalBytes = arenaHeaderBytes + static_cast<size_t>(targetBlockCount) * stride;
        checkRegionFitsIn32BitOffset(newTotalBytes, "ConcurrentArena::reserve");
        if (targetBlockCount <= header->blockCount.load(std::memory_order_acquire)) return;
        header->growLock.acquire();
        try
        {
            growLocked(targetBlockCount);
        }
        catch (...)
        {
            header->growLock.release();
            throw;
        }
        header->growLock.release();
    }

    void startupRecover()
    {
        ensureMapped();
        header->growLock.forceClear();
        BlockIndex freeChain = kNilIndex;
        BlockIndex readyChain = kNilIndex;
        const uint32_t n = header->blockCount.load(std::memory_order_relaxed);
        BlockIndex off = static_cast<BlockIndex>(arenaHeaderBytes);
        for (uint32_t i = 0; i < n; ++i, off += static_cast<BlockIndex>(stride))
        {
            ConcurrentBlockHeader& h = headerFor(off);
            const BlockState st = blockState(h.word.load(std::memory_order_relaxed));
            if (st == BlockState::READY)
            {
                h.word.store(kReadyWord, std::memory_order_relaxed);
                h.next.store(readyChain, std::memory_order_relaxed);
                readyChain = off;
            }
            else
            {
                h.word.store(kFreeWord, std::memory_order_relaxed);
                h.next.store(freeChain, std::memory_order_relaxed);
                freeChain = off;
            }
        }
        header->freeHead.store(makeHead(freeChain, 0), std::memory_order_release);
        header->readyHead.store(makeHead(readyChain, 0), std::memory_order_release);
        header->readySignal.store(0, std::memory_order_relaxed);
        header->readyWaiters.store(0, std::memory_order_relaxed);
    }

private:
    ConcurrentArena(std::string name, MappedRegion region, size_t headerBytes, size_t arenaHeaderBytes, size_t stride)
        : name(std::move(name)),
          region(std::move(region)),
          headerBytes(headerBytes),
          arenaHeaderBytes(arenaHeaderBytes),
          stride(stride)
    {
        refreshPointers();
    }

    static bool pidDead(uint32_t p, uint32_t (&pids)[8], bool (&dead)[8], unsigned& used)
    {
        for (unsigned i = 0; i < used; ++i)
        {
            if (pids[i] == p) return dead[i];
        }
        const bool d = !processAlive(static_cast<pid_t>(p));
        if (used < 8)
        {
            pids[used] = p;
            dead[used] = d;
            ++used;
        }
        return d;
    }

    static bool heldByDead(uint32_t w, uint32_t (&pids)[8], bool (&dead)[8], unsigned& used)
    {
        const BlockState st = blockState(w);
        if (st != BlockState::ALLOCATING && st != BlockState::PROCESSING) return false;
        return blockPid(w) != selfPid() && pidDead(blockPid(w), pids, dead, used);
    }

    void refreshPointers()
    {
        header = reinterpret_cast<ConcurrentArenaHeader*>(region.data());
        regionBase = reinterpret_cast<uint8_t*>(region.data());
    }

    void ensureMapped()
    {
        uint64_t needed = header->backingBytes.load(std::memory_order_acquire);
        if (needed > region.size())
        {
            region.remapTo(needed);
            refreshPointers();
        }
    }

    uint8_t* blockBase(BlockIndex idx) const noexcept
    {
        return regionBase + idx;
    }

    ConcurrentBlockHeader& headerFor(BlockIndex idx) const noexcept
    {
        return *reinterpret_cast<ConcurrentBlockHeader*>(blockBase(idx));
    }

    void* payloadPtr(BlockIndex idx) const noexcept
    {
        return blockBase(idx) + headerBytes;
    }

    BlockIndex popFree()
    {
        const uint32_t mine = packBlock(BlockState::ALLOCATING, selfPid());
        uint32_t skips = 0;
        PackedHead oldHead = header->freeHead.load(std::memory_order_acquire);
        while (true)
        {
            BlockIndex idx = headIndex(oldHead);
            if (idx == kNilIndex) return kNilIndex;
            ensureMapped();
            ConcurrentBlockHeader& h = headerFor(idx);
            BlockIndex next = h.next.load(std::memory_order_acquire);
            if (!header->freeHead.compare_exchange_weak(oldHead, makeHead(next, headGeneration(oldHead) + 1),
                                                        std::memory_order_acq_rel, std::memory_order_acquire))
            {
                continue;
            }
            uint32_t expected = kFreeWord;
            if (h.word.compare_exchange_strong(expected, mine, std::memory_order_acq_rel, std::memory_order_acquire))
            {
                return idx;
            }
            oldHead = header->freeHead.load(std::memory_order_acquire);
            if (++skips > header->blockCount.load(std::memory_order_relaxed))
            {
                header->freeHead.compare_exchange_strong(oldHead, makeHead(kNilIndex, headGeneration(oldHead) + 1),
                                                         std::memory_order_acq_rel, std::memory_order_acquire);
                return kNilIndex;
            }
        }
    }

    bool refill(bool autoGrow)
    {
        header->growLock.acquire();
        try
        {
            if (headIndex(header->freeHead.load(std::memory_order_acquire)) != kNilIndex)
            {
                header->growLock.release();
                return true;
            }
            uint32_t n = header->blockCount.load(std::memory_order_acquire);
            ensureMapped();
            uint32_t pids[8];
            bool dead[8];
            unsigned used = 0;
            BlockIndex chain = kNilIndex;
            uint32_t found = 0;
            BlockIndex off = static_cast<BlockIndex>(arenaHeaderBytes);
            for (uint32_t i = 0; i < n; ++i, off += static_cast<BlockIndex>(stride))
            {
                ConcurrentBlockHeader& h = headerFor(off);
                uint32_t w = h.word.load(std::memory_order_acquire);
                if (w != kFreeWord)
                {
                    if (!heldByDead(w, pids, dead, used)) continue;
                    if (!h.word.compare_exchange_strong(w, kFreeWord, std::memory_order_acq_rel,
                                                        std::memory_order_acquire)) continue;
                }
                h.next.store(chain, std::memory_order_release);
                chain = off;
                ++found;
            }
            const uint32_t max = maxBlocksFor(arenaHeaderBytes, stride);
            if (autoGrow && n < max && (found == 0 || uint64_t(found) * 8 < n))
            {
                const uint32_t target = n == 0 ? 1u : (n > max / 2 ? max : n * 2u);
                growLocked(target);
                for (uint32_t i = n; i < target; ++i, off += static_cast<BlockIndex>(stride))
                {
                    headerFor(off).next.store(chain, std::memory_order_release);
                    chain = off;
                }
            }
            if (chain == kNilIndex)
            {
                header->growLock.release();
                return false;
            }
            PackedHead oldHead = header->freeHead.load(std::memory_order_relaxed);
            header->freeHead.store(makeHead(chain, headGeneration(oldHead) + 1), std::memory_order_release);
        }
        catch (...)
        {
            header->growLock.release();
            throw;
        }
        header->growLock.release();
        return true;
    }

    void growLocked(uint32_t targetBlockCount)
    {
        if (targetBlockCount <= header->blockCount.load(std::memory_order_acquire)) return;
        size_t newTotalBytes = arenaHeaderBytes + static_cast<size_t>(targetBlockCount) * stride;
        checkRegionFitsIn32BitOffset(newTotalBytes, "ConcurrentArena::reserve");
        growShmObject(name, newTotalBytes);
        header->backingBytes.store(newTotalBytes, std::memory_order_release);
        ensureMapped();
        header->blockCount.store(targetBlockCount, std::memory_order_release);
    }

    std::vector<BlockIndex> claimChain(BlockIndex cur)
    {
        std::vector<BlockIndex> out;
        ensureMapped();
        const uint32_t n = header->blockCount.load(std::memory_order_acquire);
        const uint32_t me = packBlock(BlockState::PROCESSING, selfPid());
        for (uint32_t steps = 0; cur != kNilIndex && steps < n; ++steps)
        {
            ConcurrentBlockHeader& h = headerFor(cur);
            BlockIndex next = h.next.load(std::memory_order_acquire);
            uint32_t expected = kReadyWord;
            if (h.word.compare_exchange_strong(expected, me, std::memory_order_acq_rel, std::memory_order_acquire))
            {
                out.push_back(cur);
            }
            cur = next;
        }
        sortByStamp(out);
        return out;
    }

    void sortByStamp(std::vector<BlockIndex>& v) const
    {
        auto older = [this](BlockIndex a, BlockIndex b)
        {
            return static_cast<int32_t>(headerFor(a).stamp.load(std::memory_order_relaxed) -
                                        headerFor(b).stamp.load(std::memory_order_relaxed)) < 0;
        };
        std::reverse(v.begin(), v.end());
        if (!std::is_sorted(v.begin(), v.end(), older)) std::sort(v.begin(), v.end(), older);
    }

    std::string name;
    MappedRegion region;
    size_t headerBytes = 0;
    size_t arenaHeaderBytes = 0;
    size_t stride = 0;
    ConcurrentArenaHeader* header = nullptr;
    uint8_t* regionBase = nullptr;
    std::chrono::steady_clock::time_point lastHeal{};
};
}

#endif // CONCURRENT_ARENA_HPP
