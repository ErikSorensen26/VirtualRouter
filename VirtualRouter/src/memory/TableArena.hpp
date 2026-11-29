/**
 * @file TableArena.hpp
 * @brief Single-writer shared-memory arena of fixed-size blocks, each tagged with a non-zero 64-bit key.
 * @ingroup MEMORY
 */

#ifndef TABLE_ARENA_HPP
#define TABLE_ARENA_HPP

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ShmCommon.hpp"

namespace memory::shm
{
inline constexpr uint64_t kEmptyKey = 0;
inline constexpr uint64_t kTableArenaMagic = 0x314E455241504E53ull;
struct TableBlockHeader
{
    std::atomic<uint64_t> key{kEmptyKey};
};
static_assert(sizeof(TableBlockHeader) == 8, "unexpected padding in TableBlockHeader");

struct TableArenaHeader
{
    std::atomic<uint64_t> magic{0};
    std::atomic<uint32_t> blockCount{0};
    std::atomic<uint64_t> backingBytes{0};
    GrowLock growLock;
    uint32_t blockPayloadSize = 0;
    uint32_t blockStride = 0;
    uint32_t blockHeaderBytes = 0;
    uint32_t arenaHeaderBytes = 0;
};

class TableArena
{
public:
    TableArena(const TableArena&) = delete;
    TableArena& operator=(const TableArena&) = delete;
    TableArena(TableArena&&) = default;
    TableArena& operator=(TableArena&&) = default;

    static TableArena create(const std::string& name, uint32_t initBlockCount, size_t payloadSize, size_t payloadAlignment = 16)
    {
        const size_t align = checkAlignment(payloadSize, payloadAlignment, "TableArena::create");
        const size_t headerBytes = alignUp(sizeof(TableBlockHeader), align);
        const size_t stride = headerBytes + alignUp(payloadSize, align);
        const size_t arenaHeaderBytes = alignUp(sizeof(TableArenaHeader), align);
        const size_t totalBytes = arenaHeaderBytes + static_cast<size_t>(initBlockCount) * stride;
        checkRegionFitsIn32BitOffset(totalBytes, "TableArena::create");

        MappedRegion region = MappedRegion::create(name, totalBytes);
        TableArena arena(name, std::move(region), headerBytes, arenaHeaderBytes);
        arena.header->blockPayloadSize = static_cast<uint32_t>(payloadSize);
        arena.header->blockStride = static_cast<uint32_t>(stride);
        arena.header->blockHeaderBytes = static_cast<uint32_t>(headerBytes);
        arena.header->arenaHeaderBytes = static_cast<uint32_t>(arenaHeaderBytes);
        arena.header->backingBytes.store(totalBytes, std::memory_order_relaxed);
        arena.header->blockCount.store(initBlockCount, std::memory_order_relaxed);
        arena.rebuildIndex();
        arena.header->magic.store(kTableArenaMagic, std::memory_order_release);
        return arena;
    }

    static TableArena attach(const std::string& name)
    {
        MappedRegion region = MappedRegion::attach(name);
        if (region.size() < sizeof(TableArenaHeader))
        {
            throw std::runtime_error("TableArena::attach: segment '" + name + "' is smaller than one header; wrong name or not created yet");
        }
        auto* header = reinterpret_cast<TableArenaHeader*>(region.data());
        if (header->magic.load(std::memory_order_acquire) != kTableArenaMagic)
        {
            throw std::runtime_error("TableArena::attach: segment '" + name + "' is not a TableArena, or create() didn't finish");
        }
        const size_t headerBytes = header->blockHeaderBytes;
        const size_t arenaHeaderBytes = header->arenaHeaderBytes;
        if (headerBytes == 0 || arenaHeaderBytes == 0)
        {
            throw std::runtime_error("TableArena::attach: segment '" + name + "' has an uninitialized header; wrong name or create() didn't finish");
        }
        return TableArena(name, std::move(region), headerBytes, arenaHeaderBytes);
    }

    void rebuildIndex(bool recoverWriter = false)
    {
        ensureMapped();
        if (recoverWriter) header->growLock.forceClear();
        freeList.clear();
        keyIndex.clear();
        const uint32_t n = header->blockCount.load(std::memory_order_acquire);
        freeList.reserve(n);
        BlockIndex i = static_cast<BlockIndex>(arenaHeaderBytes);
        for (uint32_t count = 0; count < n; ++count, i += header->blockStride)
        {
            uint64_t key = headerFor(i).key.load(std::memory_order_acquire);
            if (key == kEmptyKey)
            {
                freeList.push_back(i);
            }
            else
            {
                keyIndex.emplace(key, i);
            }
        }
    }

    BlockIndex beginWrite(bool autoGrow = false)
    {
        ensureMapped();
        if (freeList.empty() && autoGrow)
        {
            uint32_t current = header->blockCount.load(std::memory_order_acquire);
            const uint32_t max = maxBlocksFor(arenaHeaderBytes, header->blockStride);
            if (current < max) reserve(current == 0 ? 1u : (current > max / 2 ? max : current * 2u));
        }
        if (freeList.empty()) return kNilIndex;
        BlockIndex idx = freeList.back();
        freeList.pop_back();
        return idx;
    }

    void commit(BlockIndex idx, uint64_t key)
    {
        if (key == kEmptyKey)
        {
            throw std::invalid_argument("TableArena::commit: key 0 is reserved to mean 'free'");
        }
        if (auto it = keyIndex.find(key); it != keyIndex.end() && it->second != idx)
        {
            throw std::invalid_argument("TableArena::commit: key is already committed; erase() its block first");
        }
        ensureMapped();
        headerFor(idx).key.store(key, std::memory_order_release);
        keyIndex[key] = idx;
    }

    void erase(BlockIndex idx)
    {
        ensureMapped();
        uint64_t key = headerFor(idx).key.load(std::memory_order_relaxed);
        headerFor(idx).key.store(kEmptyKey, std::memory_order_release);
        if (key != kEmptyKey) keyIndex.erase(key);
        freeList.push_back(idx);
    }

    BlockIndex lookup(uint64_t key) const noexcept
    {
        auto it = keyIndex.find(key);
        return it == keyIndex.end() ? kNilIndex : it->second;
    }

    void* data(BlockIndex idx) noexcept
    {
        ensureMapped();
        return payloadPtr(idx);
    }

    const void* data(BlockIndex idx) const noexcept
    {
        const_cast<TableArena*>(this)->ensureMapped();
        return payloadPtr(idx);
    }

    size_t payloadSize() const noexcept
    {
        return header->blockPayloadSize;
    }

    size_t blockCount() const noexcept
    {
        return header->blockCount.load(std::memory_order_acquire);
    }

    size_t localFreeCount() const noexcept
    {
        return freeList.size();
    }

    void reserve(uint32_t targetBlockCount)
    {
        ensureMapped();
        if (targetBlockCount <= header->blockCount.load(std::memory_order_acquire)) return;
        size_t newTotalBytes = arenaHeaderBytes + static_cast<size_t>(targetBlockCount) * header->blockStride;
        checkRegionFitsIn32BitOffset(newTotalBytes, "TableArena::reserve");
        header->growLock.acquire();
        try
        {
            uint32_t current = header->blockCount.load(std::memory_order_acquire);
            if (targetBlockCount > current)
            {
                growShmObject(name, newTotalBytes);
                header->backingBytes.store(newTotalBytes, std::memory_order_release);
                ensureMapped();
                header->blockCount.store(targetBlockCount, std::memory_order_release);
                freeList.reserve(freeList.size() + (targetBlockCount - current));
                BlockIndex off = static_cast<BlockIndex>(arenaHeaderBytes + static_cast<uint64_t>(current) * header->blockStride);
                for (uint32_t i = current; i < targetBlockCount; ++i, off += header->blockStride)
                {
                    freeList.push_back(off);
                }
            }
        }
        catch (...)
        {
            header->growLock.release();
            throw; 
        }
        header->growLock.release();
    }

private:
    TableArena(std::string name, MappedRegion region, size_t headerBytes, size_t arenaHeaderBytes)
        : name(std::move(name)),
          region(std::move(region)),
          headerBytes(headerBytes),
          arenaHeaderBytes(arenaHeaderBytes)
    {
        refreshPointers();
    }

    void refreshPointers()
    {
        header = reinterpret_cast<TableArenaHeader*>(region.data());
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

    TableBlockHeader& headerFor(BlockIndex idx) const noexcept
    {
        return *reinterpret_cast<TableBlockHeader*>(blockBase(idx));
    }

    void* payloadPtr(BlockIndex idx) const noexcept
    {
        return blockBase(idx) + headerBytes;
    }

    std::string name;
    MappedRegion region;
    size_t headerBytes = 0;
    size_t arenaHeaderBytes = 0;
    TableArenaHeader* header = nullptr;
    uint8_t* regionBase = nullptr;

    std::vector<BlockIndex> freeList;
    std::unordered_map<uint64_t, BlockIndex> keyIndex;
};
}

#endif // TABLE_ARENA_HPP
