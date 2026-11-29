#pragma once
//
// snapshot_arena.hpp
//
// The "non thread safe" pre-allocated pool: exactly one writer process,
// any number of read-only processes. No in-band garbage collection list
// at all — per block, there is just a `key` (0 == empty/free). The
// writer is the only thing that ever allocates or frees, so there is no
// need for a shared, cross-process free structure; its free list lives
// in its own private process memory and is rebuilt by scanning the arena
// (rebuild_index()), which doubles as crash recovery: a block that was
// claimed via begin_write() but never committed (crash mid-write) still
// reads back key == 0, so the scan puts it back on the free list exactly
// as if it had been explicitly erased. There is deliberately no separate
// bookkeeping for "in flight" — the key field already carries enough
// information on its own.
//
// Readers get read/write access to the mapping (shared memory has no
// concept of a cross-process read-only *mapping* that still lets the
// writer write to the same pages — PROT_READ for everyone would block
// the writer too), but this library never calls a mutating method
// (begin_write/commit/erase/reserve) except from whatever process the
// caller designates as the writer; that's a usage contract, not
// something enforced here, matching the spec's explicit "races here are
// allowed" — a reader may observe a block mid-write (a torn read). Don't
// put anything in this arena where a torn read would violate an
// invariant you actually depend on.
//
// Index discovery for readers is snapshot-based by construction: a
// reader's local key -> index map only reflects what rebuild_index() saw
// at the time it ran. If the writer commits new keys afterward, a reader
// that wants to see them has to call rebuild_index() again (or, cheaper,
// track the writer's own newly-committed keys through some other
// notification channel if you need live discovery — that's a different,
// additional feature from what's described, not something assumed here).
//
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include "shm_common.hpp"

namespace shm {

inline constexpr std::uint64_t kEmptyKey = 0;

// Written last by create(), checked first by attach(); see kConcurrentArenaMagic.
inline constexpr std::uint64_t kSnapshotArenaMagic = 0x314E455241504E53ull;  // "SNPAREN1"

struct SnapshotBlockHeader {
    std::atomic<std::uint64_t> key{kEmptyKey};
};
static_assert(sizeof(SnapshotBlockHeader) == 8, "unexpected padding in SnapshotBlockHeader");

struct SnapshotArenaHeader {
    std::atomic<std::uint64_t> magic{0};  // kSnapshotArenaMagic once create() has finished
    std::atomic<std::uint32_t> block_count{0};
    std::atomic<std::uint64_t> backing_bytes{0};
    GrowLock grow_lock;
    std::uint32_t block_payload_size = 0;
    std::uint32_t block_stride = 0;
    std::uint32_t block_header_bytes = 0;
    std::uint32_t arena_header_bytes = 0;
};
// See concurrent_arena.hpp's note on default member initializers: none of
// them run over raw mmap bytes. create() explicitly commits every field
// that matters; attach() only ever reads what a prior create()/reserve()
// already committed.

class SnapshotArena {
public:
    SnapshotArena(const SnapshotArena&) = delete;
    SnapshotArena& operator=(const SnapshotArena&) = delete;
    SnapshotArena(SnapshotArena&&) = default;
    SnapshotArena& operator=(SnapshotArena&&) = default;

    static SnapshotArena create(const std::string& name, std::uint32_t initial_block_count,
                                 std::size_t payload_size, std::size_t payload_alignment = 16) {
        // const std::size_t header_bytes = align_up(sizeof(SnapshotBlockHeader), payload_alignment);
        // const std::size_t stride = header_bytes + align_up(payload_size, payload_alignment);
        // const std::size_t arena_header_bytes = align_up(sizeof(SnapshotArenaHeader), payload_alignment);
        const std::size_t align = checked_alignment(payload_size, payload_alignment, "SnapshotArena::create");
        const std::size_t header_bytes = align_up(sizeof(SnapshotBlockHeader), align);
        const std::size_t stride = header_bytes + align_up(payload_size, align);
        const std::size_t arena_header_bytes = align_up(sizeof(SnapshotArenaHeader), align);
        const std::size_t total_bytes =
            arena_header_bytes + static_cast<std::size_t>(initial_block_count) * stride;
        check_region_fits_in_32bit_offset(total_bytes, "SnapshotArena::create");

        MappedRegion region = MappedRegion::create(name, total_bytes);
        SnapshotArena arena(name, std::move(region), header_bytes, arena_header_bytes);
        arena.header_->block_payload_size = static_cast<std::uint32_t>(payload_size);
        arena.header_->block_stride = static_cast<std::uint32_t>(stride);
        arena.header_->block_header_bytes = static_cast<std::uint32_t>(header_bytes);
        arena.header_->arena_header_bytes = static_cast<std::uint32_t>(arena_header_bytes);
        arena.header_->backing_bytes.store(total_bytes, std::memory_order_relaxed);
        arena.header_->block_count.store(initial_block_count, std::memory_order_relaxed);
        // Every block is zero-filled (key == 0, i.e. already free); build
        // the writer's local free list/index to match.
        arena.rebuild_index();
        arena.header_->magic.store(kSnapshotArenaMagic, std::memory_order_release);  // last
        return arena;
    }

    static SnapshotArena attach(const std::string& name) {
        MappedRegion region = MappedRegion::attach(name);
        if (region.size() < sizeof(SnapshotArenaHeader)) {
            throw std::runtime_error("SnapshotArena::attach: segment '" + name +
                                      "' is smaller than one header; wrong name or not created yet");
        }
        auto* header = reinterpret_cast<SnapshotArenaHeader*>(region.data());
        if (header->magic.load(std::memory_order_acquire) != kSnapshotArenaMagic) {
            throw std::runtime_error("SnapshotArena::attach: segment '" + name +
                                      "' is not a SnapshotArena, or create() didn't finish");
        }
        const std::size_t header_bytes = header->block_header_bytes;
        const std::size_t arena_header_bytes = header->arena_header_bytes;
        if (header_bytes == 0 || arena_header_bytes == 0) {
            throw std::runtime_error("SnapshotArena::attach: segment '" + name +
                                      "' has an uninitialized header; wrong name or create() didn't finish");
        }
        // NOTE: does not call rebuild_index() — a writer recovering after
        // a crash must call it explicitly before calling begin_write(),
        // and a plain reader decides for itself when a (re)scan is worth
        // the O(block_count) cost. See the class-level comment on
        // snapshot-based discovery.
        return SnapshotArena(name, std::move(region), header_bytes, arena_header_bytes);
    }

    // Scans every block and rebuilds, from scratch, both the local free
    // list and the local key -> index map. A block claimed via
    // begin_write() but never committed still has key == 0, so it is
    // indistinguishable here from a block that was always free — exactly
    // the point. Safe for a plain reader to call any time, concurrently
    // with a fully live writer, to get a fresh snapshot of what keys
    // currently exist (see the class comment on why that snapshot can
    // still miss keys committed after the call returns).
    //
    // Pass recovering_writer=true ONLY when you are the writer, calling
    // this immediately after attach()ing following your OWN crash, with
    // no begin_write()/commit()/erase() call made yet and no other
    // process acting as writer concurrently. That — and only that — is
    // when it's safe to also force-clear grow_lock: a lock still held at
    // that point can only be a reserve() call that crashed mid-grow and
    // never released it, which would otherwise wedge every future
    // reserve() forever. Passing true from a plain reader, or from a
    // writer that is not actually in an exclusive restart window, can
    // rip the lock out from under a reserve() that is genuinely still in
    // progress, letting two growers race — so the default is false.
    void rebuild_index(bool recovering_writer = false) {
        ensure_mapped();
        CRASH(105)
        if (recovering_writer) header_->grow_lock.force_clear();
        CRASH(106)
        free_list_.clear();
        key_index_.clear();
        const std::uint32_t n = header_->block_count.load(std::memory_order_acquire);
        free_list_.reserve(n);
        // i (a byte offset, see shm_common.hpp note 1) starts right after
        // the header — the first real block — never at 0 itself.
        BlockIndex i = static_cast<BlockIndex>(arena_header_bytes_);
        for (std::uint32_t count = 0; count < n; ++count, i += header_->block_stride) {
            std::uint64_t key = header_for(i).key.load(std::memory_order_acquire);
            CRASH(107)
            if (key == kEmptyKey) {
                free_list_.push_back(i);
            } else {
                key_index_.emplace(key, i);
            }
        }
        CRASH(108)
    }

    // Writer-side only. Claims a block from the local free list (built by
    // rebuild_index() and kept up to date by commit()/erase()). The
    // block's key is still kEmptyKey at this point — write your payload
    // via data(idx), then call commit(idx, key). Returns kNilIndex if the
    // free list is empty; with auto_grow=true, reserve()s a doubled
    // capacity first and retries once.
    BlockIndex begin_write(bool auto_grow = false) {
        ensure_mapped();
        CRASH(109)
        if (free_list_.empty() && auto_grow) {
            std::uint32_t current = header_->block_count.load(std::memory_order_acquire);
            CRASH(110)
            // reserve(current == 0 ? 1u : current * 2u);
            // Clamped to the 4 GiB ceiling: it used to throw there instead of returning kNilIndex.
            const std::uint32_t max = max_blocks_for(arena_header_bytes_, header_->block_stride);
            if (current < max) reserve(current == 0 ? 1u : (current > max / 2 ? max : current * 2u));
            CRASH(111)
        }
        if (free_list_.empty()) return kNilIndex;
        BlockIndex idx = free_list_.back();
        CRASH(112)
        free_list_.pop_back();
        CRASH(113)
        return idx;
    }

    // Writer-side only. Publishes idx under `key` (must not be
    // kEmptyKey — 0 is reserved to mean "this block is free"; see
    // shm_common.hpp's design notes on this tradeoff). This is the single
    // atomic store that makes the write visible to readers; do it only
    // after the payload itself is fully written.
    //
    // Throws std::invalid_argument if `key` is already committed on
    // another block. It used to overwrite the local index entry only: the
    // old block kept the key in shared memory, so it was never freed
    // (leaked for good) and readers' scans saw the key on two blocks.
    // Replacing a published block isn't part of this design (design note
    // 5); to replace a key, erase() its block first, then commit().
    void commit(BlockIndex idx, std::uint64_t key) {
        if (key == kEmptyKey) {
            throw std::invalid_argument("SnapshotArena::commit: key 0 is reserved to mean 'free'");
        }
        if (auto it = key_index_.find(key); it != key_index_.end() && it->second != idx) {
            throw std::invalid_argument("SnapshotArena::commit: key is already committed; erase() its block first");
        }
        ensure_mapped();
        CRASH(114)
        header_for(idx).key.store(key, std::memory_order_release);
        CRASH(115)
        key_index_[key] = idx;
        CRASH(116)
    }

    // Writer-side only. Clears idx's key (making it free to any reader
    // scanning the arena) and returns it to the local free list.
    void erase(BlockIndex idx) {
        ensure_mapped();
        CRASH(117)
        std::uint64_t key = header_for(idx).key.load(std::memory_order_relaxed);
        CRASH(118)
        header_for(idx).key.store(kEmptyKey, std::memory_order_release);
        CRASH(119)
        if (key != kEmptyKey) key_index_.erase(key);
        CRASH(120)
        free_list_.push_back(idx);
        CRASH(121)
    }

    // O(1) via the local snapshot index — see the class comment on why
    // this only reflects keys seen as of the last rebuild_index() (plus,
    // for the writer itself, anything it has committed/erased since).
    BlockIndex lookup(std::uint64_t key) const noexcept {
        auto it = key_index_.find(key);
        return it == key_index_.end() ? kNilIndex : it->second;
    }

    void* data(BlockIndex idx) noexcept {
        ensure_mapped();
        return payload_ptr(idx);
    }
    const void* data(BlockIndex idx) const noexcept {
        const_cast<SnapshotArena*>(this)->ensure_mapped();
        return payload_ptr(idx);
    }

    std::size_t payload_size() const noexcept { return header_->block_payload_size; }
    std::uint32_t block_count() const noexcept {
        return header_->block_count.load(std::memory_order_acquire);
    }
    std::size_t local_free_count() const noexcept { return free_list_.size(); }

    // Writer-side only (by convention; see the class comment — nothing
    // technically stops another process from calling this, but only the
    // writer has a local free list that benefits from it). Grows the
    // backing object to at least target_block_count blocks and appends
    // the new, already-zero-filled (i.e. already free) indices straight
    // onto the local free list — no shared free structure to link them
    // into for this arena, unlike ConcurrentArena.
    //
    // The ceiling check now runs before the lock is taken, and any throw
    // under the lock releases it. Both used to leave it held by a live pid,
    // wedging every later reserve().
    void reserve(std::uint32_t target_block_count) {
        ensure_mapped();
        CRASH(122)
        if (target_block_count <= header_->block_count.load(std::memory_order_acquire)) return;
        std::size_t new_total_bytes =
            arena_header_bytes_ + static_cast<std::size_t>(target_block_count) * header_->block_stride;
        check_region_fits_in_32bit_offset(new_total_bytes, "SnapshotArena::reserve");
        CRASH(123)
        header_->grow_lock.acquire();
        CRASH(124)
        try {
            std::uint32_t current = header_->block_count.load(std::memory_order_acquire);
            CRASH(125)
            if (target_block_count > current) {
                grow_shm_object(name_, new_total_bytes);
                CRASH(126)
                header_->backing_bytes.store(new_total_bytes, std::memory_order_release);
                CRASH(127)
                ensure_mapped();
                CRASH(128)
                header_->block_count.store(target_block_count, std::memory_order_release);
                CRASH(129)
                free_list_.reserve(free_list_.size() + (target_block_count - current));
                // off is a byte offset (see shm_common.hpp note 1), not a
                // block number — step by stride from where block_count left off.
                BlockIndex off = static_cast<BlockIndex>(arena_header_bytes_ +
                                                          static_cast<std::uint64_t>(current) * header_->block_stride);
                for (std::uint32_t i = current; i < target_block_count; ++i, off += header_->block_stride) {
                    free_list_.push_back(off);  // already key == 0 from ftruncate's zero-fill
                    CRASH(130)
                }
            }
        } catch (...) {
            header_->grow_lock.release();
            throw;
        }
        CRASH(131)
        header_->grow_lock.release();
        CRASH(132)
    }

private:
    SnapshotArena(std::string name, MappedRegion region, std::size_t header_bytes,
                  std::size_t arena_header_bytes)
        : name_(std::move(name)),
          region_(std::move(region)),
          header_bytes_(header_bytes),
          arena_header_bytes_(arena_header_bytes) {
        setRandom();
        refresh_pointers();
    }

    void refresh_pointers() {
        header_ = reinterpret_cast<SnapshotArenaHeader*>(region_.data());
        region_base_ = reinterpret_cast<std::byte*>(region_.data());
    }

    void ensure_mapped() {
        std::uint64_t needed = header_->backing_bytes.load(std::memory_order_acquire);
        CRASH(133)
        if (needed > region_.size()) {
            region_.remap_to(needed);
            CRASH(134)
            refresh_pointers();
            CRASH(135)
        }
    }

    // idx is a byte offset from the start of the mapped region (see
    // shm_common.hpp note 1), not a block number.
    std::byte* block_base(BlockIndex idx) const noexcept { return region_base_ + idx; }
    SnapshotBlockHeader& header_for(BlockIndex idx) const noexcept {
        return *reinterpret_cast<SnapshotBlockHeader*>(block_base(idx));
    }
    void* payload_ptr(BlockIndex idx) const noexcept { return block_base(idx) + header_bytes_; }

    std::string name_;
    MappedRegion region_;
    std::size_t header_bytes_ = 0;
    std::size_t arena_header_bytes_ = 0;
    SnapshotArenaHeader* header_ = nullptr;
    std::byte* region_base_ = nullptr;  // region_.data(); BlockIndex values are offsets from here

    // Writer-local state. Harmless (just extra memory) if a reader builds
    // these too; a reader simply never calls begin_write()/commit()/erase().
    std::vector<BlockIndex> free_list_;
    std::unordered_map<std::uint64_t, BlockIndex> key_index_;
};

}  // namespace shm
