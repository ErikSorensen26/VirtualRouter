#pragma once
//
// concurrent_arena.hpp
//
// The "thread safe" (really: safe for any mix of threads AND separate
// processes, since nothing here is address-space-specific) fixed-size
// block pool. Resizable (grow-only — see shm_common.hpp's design-notes
// comment #6 for why shrink is intentionally not supported).
//
// THE FLAG IS THE TRUTH, THE LISTS ARE ONLY AN INDEX
//
// Every block has one atomic 32-bit word: its state in the low 8 bits and,
// while someone holds it, the holder's pid in the high 24. Every change of
// ownership is exactly one atomic operation on that word:
//
//     Free --CAS--> Allocating(pid) --store--> Ready --CAS--> Processing(pid)
//      ^                 |                                        |
//      +---- store ------+------------------ store ---------------+
//            free()                           free()
//
// The free list and the ready chain are just indexes that point at blocks
// whose word says Free or Ready. Nothing is ever taken off either list
// without claiming the word by CAS first, so a stale, half-built or damaged
// list can delay a block but never hand it to two holders. Because the
// lists are only an index, they are rebuilt from the words instead of being
// maintained exactly:
//
//   - free() is a single store (word = Free). It does not push the block.
//   - When the free list runs dry, one process (under GrowLock) rescans
//     every word and links all Free blocks into a new list. It also turns a
//     dead pid's Allocating blocks back into Free. Only if the rescan finds
//     little (under 1/8 of the blocks) does the arena grow, and growing is
//     just "extend the object, raise block_count": new blocks are zero,
//     i.e. Free, and the same rescan links them. Nothing is linked one by
//     one, so a kill at any point leaves at most an unlinked Free block,
//     which the next rescan finds.
//   - The ready chain is drained by exchange() plus a CAS claim per block.
//     When a consumer is idle (at most every kHealInterval), it also scans
//     the words: any Ready block on no chain (a producer killed before its
//     push, a consumer killed right after its exchange) is claimed and
//     delivered.
//   - A block whose holder pid is dead goes straight back to Free, whether
//     it was Allocating or Processing: its contents may be half-written or
//     half-processed, so they are never delivered (again). Delivery is
//     at-most-once; retrying is the protocol's job (routes are acked to the
//     neighbor only once installed, and re-sent otherwise).
//   - Each published block carries a stamp from a shared counter; every
//     batch is returned sorted by it, i.e. in publication order.
//
// What still needs startup_recover(): a holder whose pid was recycled into
// a live process looks alive, so its blocks wait (same accepted edge case
// as GrowLock). startup_recover() resets everything from the words alone.
//
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "futex_util.hpp"
#include "shm_common.hpp"

// Crash-injection harness (rvalue, setRandom, crash, CRASH) moved to shm_common.hpp so SnapshotArena can share it.

namespace shm {

enum class BlockState : std::uint8_t { Free = 0, Allocating = 1, Ready = 2, Processing = 3 };

// Written last by create() and checked first by attach(), so attach() can
// tell a finished arena from a half-initialized one (or a segment that
// isn't a ConcurrentArena at all).
inline constexpr std::uint64_t kConcurrentArenaMagic = 0x324E455241434F43ull;  // "COCAREN2"

// How often an idle consumer scans the block words for messages that are
// Ready but on no chain (crash leftovers). Also the longest a blocking wait
// sleeps before checking again.
inline constexpr std::chrono::milliseconds kHealInterval{100};

// Block word layout: low 8 bits = BlockState, high 24 bits = holder pid
// (Linux pids are at most 2^22). Free is all zero, which is exactly what a
// freshly grown, zero-filled block already contains.
inline constexpr std::uint32_t pack_block(BlockState s, std::uint32_t pid = 0) noexcept {
    return static_cast<std::uint32_t>(s) | (pid << 8);
}
inline constexpr BlockState block_state(std::uint32_t w) noexcept { return static_cast<BlockState>(w & 0xFF); }
inline constexpr std::uint32_t block_pid(std::uint32_t w) noexcept { return w >> 8; }
inline constexpr std::uint32_t kFreeWord = 0;
inline constexpr std::uint32_t kReadyWord = pack_block(BlockState::Ready);

// No C++ constructor ever runs over these structs: they are laid directly
// on shared memory via reinterpret_cast. create() stores every field that
// matters; attach() only reads.

// Fixed per-block header, placed immediately before the block's payload.
// `next` is the free-list link while Free and the ready-chain link while
// Ready. It lives here rather than in the payload so a rescan never writes
// into memory a racing holder may be filling, and so a stale link is always
// some block's offset (or nil), never user data.
struct ConcurrentBlockHeader {
    std::atomic<std::uint32_t> word{kFreeWord};  // state | holder pid << 8
    std::atomic<std::uint32_t> next{kNilIndex};  // list link (offset), meaning depends on state
    std::atomic<std::uint32_t> stamp{0};         // publish order, set by mark_ready()
    std::uint32_t reserved = 0;
};
static_assert(sizeof(ConcurrentBlockHeader) == 16, "unexpected padding in ConcurrentBlockHeader");

struct ConcurrentArenaHeader {
    std::atomic<std::uint64_t> magic{0};          // kConcurrentArenaMagic once create() has finished
    std::atomic<PackedHead> free_head{kEmptyHead};
    std::atomic<PackedHead> ready_head{kEmptyHead};
    std::atomic<std::uint32_t> ready_signal{0};   // futex word; bumped on every mark_ready()
    std::atomic<std::uint32_t> ready_waiters{0};  // consumers inside futex_wait; mark_ready() skips the wake syscall at 0
    std::atomic<std::uint32_t> block_count{0};    // logical capacity, usable right now
    std::atomic<std::uint32_t> publish_seq{0};    // source of block stamps
    std::atomic<std::uint64_t> backing_bytes{0};  // bytes the backing object has been grown to
    GrowLock grow_lock;                           // serializes rescans and growth (the slow path only)
    std::uint32_t block_payload_size = 0;   // bytes available to the caller per block
    std::uint32_t block_stride = 0;         // header + payload + padding, i.e. distance between blocks
    std::uint32_t block_header_bytes = 0;   // sizeof(ConcurrentBlockHeader), aligned up
    std::uint32_t arena_header_bytes = 0;   // sizeof(ConcurrentArenaHeader), aligned up — the offset of the first block
};

class ConcurrentArena {
public:
    ConcurrentArena(const ConcurrentArena&) = delete;
    ConcurrentArena& operator=(const ConcurrentArena&) = delete;
    ConcurrentArena(ConcurrentArena&&) = default;
    ConcurrentArena& operator=(ConcurrentArena&&) = default;

    // Creates a brand-new arena: `initial_block_count` blocks of
    // `payload_size` bytes each, aligned to `payload_alignment` (default
    // 16). Call this exactly once, from whichever process stands up the
    // segment; every other process calls attach().
    static ConcurrentArena create(const std::string& name, std::uint32_t initial_block_count,
                                   std::size_t payload_size, std::size_t payload_alignment = 16) {
        const std::size_t align = checked_alignment(payload_size, payload_alignment, "ConcurrentArena::create");
        const std::size_t header_bytes = align_up(sizeof(ConcurrentBlockHeader), align);
        const std::size_t stride = header_bytes + align_up(payload_size, align);
        const std::size_t arena_header_bytes = align_up(sizeof(ConcurrentArenaHeader), align);
        const std::size_t total_bytes =
            arena_header_bytes + static_cast<std::size_t>(initial_block_count) * stride;
        check_region_fits_in_32bit_offset(total_bytes, "ConcurrentArena::create");

        MappedRegion region = MappedRegion::create(name, total_bytes);
        ConcurrentArena arena(name, std::move(region), header_bytes, arena_header_bytes, stride);
        CRASH(1)
        arena.header_->block_payload_size = static_cast<std::uint32_t>(payload_size);
        CRASH(2)
        arena.header_->block_stride = static_cast<std::uint32_t>(stride);
        CRASH(3)
        arena.header_->block_header_bytes = static_cast<std::uint32_t>(header_bytes);
        CRASH(4)
        arena.header_->arena_header_bytes = static_cast<std::uint32_t>(arena_header_bytes);
        CRASH(5)
        arena.header_->backing_bytes.store(total_bytes, std::memory_order_relaxed);
        CRASH(6)
        arena.header_->block_count.store(initial_block_count, std::memory_order_relaxed);
        CRASH(7)
        // Every block is zero, i.e. Free; this just links them up. "Fresh
        // create" and "recovery" are the same code path on purpose.
        arena.startup_recover();
        CRASH(8)
        arena.header_->magic.store(kConcurrentArenaMagic, std::memory_order_release);  // last
        CRASH(9)
        return arena;
    }

    // Attaches to an existing arena by name. Reads its layout straight from
    // the mapped header, so the caller needs to know nothing about it.
    static ConcurrentArena attach(const std::string& name) {
        MappedRegion region = MappedRegion::attach(name);
        if (region.size() < sizeof(ConcurrentArenaHeader)) {
            throw std::runtime_error("ConcurrentArena::attach: segment '" + name +
                                      "' is smaller than one header; wrong name or not created yet");
        }
        auto* header = reinterpret_cast<ConcurrentArenaHeader*>(region.data());
        if (header->magic.load(std::memory_order_acquire) != kConcurrentArenaMagic) {
            throw std::runtime_error("ConcurrentArena::attach: segment '" + name +
                                      "' is not a ConcurrentArena, or create() didn't finish");
        }
        const std::size_t header_bytes = header->block_header_bytes;
        const std::size_t arena_header_bytes = header->arena_header_bytes;
        const std::size_t stride = header->block_stride;
        if (header_bytes == 0 || arena_header_bytes == 0 || stride == 0) {
            throw std::runtime_error("ConcurrentArena::attach: segment '" + name +
                                      "' has an uninitialized header; wrong name or create() didn't finish");
        }
        return ConcurrentArena(name, std::move(region), header_bytes, arena_header_bytes, stride);
    }

    // Claims a Free block and returns its offset, or kNilIndex if none is
    // free. When the free list is empty this rescans the block words (that
    // is how freed blocks become allocatable again), and with
    // auto_grow=true it grows the arena when the rescan finds under 1/8 of
    // the blocks free, up to the 4 GiB ceiling. See the resizing note in
    // shm_common.hpp for why growth is opt-in.
    BlockIndex allocate(bool auto_grow = false) {
        ensure_mapped();
        for (;;) {
            BlockIndex idx = pop_free();
            if (idx != kNilIndex) return idx;
            if (!refill(auto_grow)) return kNilIndex;
        }
    }

    // Publishes an allocated block: stamps it, flips its word to Ready (the
    // single store that makes the message exist), then links it into the
    // ready chain and wakes a waiting consumer. If the process dies after
    // the flip but before the link, an idle consumer's scan still finds it.
    // Calling this on a block you don't hold is a caller bug and is not
    // checked (design note 1).
    void mark_ready(BlockIndex idx) {
        ensure_mapped();
        ConcurrentBlockHeader& h = header_for(idx);
        CRASH(10)
        h.stamp.store(header_->publish_seq.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        CRASH(11)
        h.word.store(kReadyWord, std::memory_order_release);
        CRASH(12)
        PackedHead old_head = header_->ready_head.load(std::memory_order_acquire);
        CRASH(13)
        for (;;) {
            h.next.store(head_index(old_head), std::memory_order_release);
            CRASH(14)
            PackedHead new_head = make_head(idx, head_generation(old_head) + 1);
            CRASH(15)
            if (header_->ready_head.compare_exchange_weak(old_head, new_head,
                                                           std::memory_order_acq_rel,
                                                           std::memory_order_acquire)) {
                CRASH(16)
                break;
            }
            CRASH(17)
        }
        // The wake is a syscall; skip it when no consumer is waiting. seq_cst
        // here and in wait_and_drain_ready() guarantees that if this load sees
        // no waiter, the would-be waiter sees the bumped signal and our push.
        CRASH(18)
        header_->ready_signal.fetch_add(1, std::memory_order_seq_cst);
        CRASH(19)
        if (header_->ready_waiters.load(std::memory_order_seq_cst) != 0) {
            CRASH(20)
            futex_wake(header_->ready_signal, 1);
        }
        CRASH(21)
    }

    // Takes every published block this consumer can claim and returns them
    // in publication order, each now Processing and held by this process:
    // free() each when done. Blocks up to timeout_ms if nothing is ready
    // (-1 = forever, 0 = don't wait). While idle it scans the block words at
    // most every kHealInterval (see drain_by_scan()), so a message stranded
    // by a crash is delivered within about that long.
    std::vector<BlockIndex> wait_and_drain_ready(int timeout_ms = -1) {
        ensure_mapped();
        using Clock = std::chrono::steady_clock;
        const bool bounded = timeout_ms >= 0;
        const auto deadline =
            bounded ? Clock::now() + std::chrono::milliseconds(timeout_ms) : Clock::time_point{};

        for (;;) {
            if (head_index(header_->ready_head.load(std::memory_order_acquire)) != kNilIndex) {
                PackedHead drained = header_->ready_head.exchange(kEmptyHead, std::memory_order_acq_rel);
                CRASH(22)
                std::vector<BlockIndex> out = claim_chain(head_index(drained));
                CRASH(23)
                if (!out.empty()) return out;
                CRASH(24)
                continue;  // another consumer claimed everything first; recheck
            }
            const auto now = Clock::now();
            if (now - last_heal_ >= kHealInterval) {
                std::vector<BlockIndex> out = drain_by_scan();
                CRASH(25)
                if (!out.empty()) return out;
            }
            if (timeout_ms == 0) return {};
            int wait_budget_ms = static_cast<int>(kHealInterval.count());
            CRASH(26)
            if (bounded) {
                auto remaining = deadline - Clock::now();
                if (remaining <= std::chrono::milliseconds(0)) return {};
                wait_budget_ms = std::min<int>(
                    wait_budget_ms,
                    static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count()));
            }
            // Announce ourselves before sampling the signal and rechecking the
            // head, so mark_ready() either sees us and wakes, or we see its push.
            header_->ready_waiters.fetch_add(1, std::memory_order_seq_cst);
            CRASH(27)
            std::uint32_t signal_before = header_->ready_signal.load(std::memory_order_seq_cst);
            CRASH(28)
            if (head_index(header_->ready_head.load(std::memory_order_seq_cst)) == kNilIndex) {
                CRASH(29)
                futex_wait(header_->ready_signal, signal_before, wait_budget_ms);
            }
            CRASH(30)
            header_->ready_waiters.fetch_sub(1, std::memory_order_seq_cst);
            CRASH(31)
        }
    }

    // The healing drain: scans every block word and claims, in publication
    // order, every Ready block (whether or not it is on a chain). Blocks a
    // dead pid was holding are freed on the way, never delivered. Called
    // automatically by an idle wait_and_drain_ready(); public so a consumer
    // can force it.
    std::vector<BlockIndex> drain_by_scan() {
        last_heal_ = std::chrono::steady_clock::now();
        const std::uint32_t n = header_->block_count.load(std::memory_order_acquire);
        ensure_mapped();
        const std::uint32_t me = pack_block(BlockState::Processing, self_pid());
        std::uint32_t pids[8];
        bool dead[8];
        unsigned used = 0;
        std::vector<BlockIndex> out;
        BlockIndex off = static_cast<BlockIndex>(arena_header_bytes_);
        for (std::uint32_t i = 0; i < n; ++i, off += static_cast<BlockIndex>(stride_)) {
            std::atomic<std::uint32_t>& word = header_for(off).word;
            std::uint32_t w = word.load(std::memory_order_acquire);
            if (w == kReadyWord) {
                CRASH(32)
                if (word.compare_exchange_strong(w, me, std::memory_order_acq_rel, std::memory_order_acquire)) {
                    CRASH(33)
                    out.push_back(off);
                }
                CRASH(34)
            } else if (held_by_dead(w, pids, dead, used)) {
                CRASH(35)
                word.compare_exchange_strong(w, kFreeWord, std::memory_order_acq_rel, std::memory_order_acquire);
                CRASH(36)
            }
        }
        CRASH(37)
        sort_by_stamp(out);
        CRASH(38)
        return out;
    }

    // Returns a held block (Allocating or Processing) to Free: one store.
    // It becomes allocatable again at the next rescan. Freeing a block you
    // don't hold is a caller bug and is not checked (design note 1).
    void free(BlockIndex idx) {
        ensure_mapped();
        CRASH(39)
        header_for(idx).word.store(kFreeWord, std::memory_order_release);
        CRASH(40)
    }

    void* data(BlockIndex idx) noexcept {
        ensure_mapped();
        CRASH(41)
        return payload_ptr(idx);
    }
    const void* data(BlockIndex idx) const noexcept {
        const_cast<ConcurrentArena*>(this)->ensure_mapped();
        return payload_ptr(idx);
    }

    std::size_t payload_size() const noexcept { return header_->block_payload_size; }
    std::uint32_t block_count() const noexcept {
        return header_->block_count.load(std::memory_order_acquire);
    }

    // Test/debug hook: takes grow_lock and returns WITHOUT releasing it, so a
    // test can _exit() and simulate "a grower crashed holding the lock".
    void debug_acquire_grow_lock_and_abandon() {
        ensure_mapped();
        CRASH(42)
        header_->grow_lock.acquire();
    }

    // Grows the arena to at least target_block_count blocks: extends the
    // object and raises block_count. The new blocks are zero (Free) and are
    // linked by the next rescan, so there is nothing to finish if this
    // process dies part-way. The ceiling check runs before the lock, and any
    // throw under the lock releases it.
    void reserve(std::uint32_t target_block_count) {
        ensure_mapped();
        std::size_t new_total_bytes =
            arena_header_bytes_ + static_cast<std::size_t>(target_block_count) * stride_;
        check_region_fits_in_32bit_offset(new_total_bytes, "ConcurrentArena::reserve");
        CRASH(43)
        if (target_block_count <= header_->block_count.load(std::memory_order_acquire)) return;
        header_->grow_lock.acquire();
        CRASH(44)
        try {
            grow_locked(target_block_count);
            CRASH(45)
        } catch (...) {
            header_->grow_lock.release();
            throw;
        }
        CRASH(46)
        header_->grow_lock.release();
    }

    // Must be called by exactly one process, with no other process touching
    // the arena. Resets every block from its word alone: Ready stays Ready,
    // everything else (Free, and anything a holder left Allocating or
    // Processing) becomes Free — held contents are never delivered again —
    // and both lists are rebuilt. Also how create() builds the first free
    // list.
    void startup_recover() {
        ensure_mapped();
        // Safe only because of this method's precondition: a held lock here
        // can only belong to a process that crashed holding it.
        header_->grow_lock.force_clear();
        CRASH(47)
        BlockIndex free_chain = kNilIndex;
        BlockIndex ready_chain = kNilIndex;
        const std::uint32_t n = header_->block_count.load(std::memory_order_relaxed);
        BlockIndex off = static_cast<BlockIndex>(arena_header_bytes_);
        for (std::uint32_t i = 0; i < n; ++i, off += static_cast<BlockIndex>(stride_)) {
            ConcurrentBlockHeader& h = header_for(off);
            CRASH(48)
            const BlockState st = block_state(h.word.load(std::memory_order_relaxed));
            CRASH(49)
            if (st == BlockState::Ready) {
                h.word.store(kReadyWord, std::memory_order_relaxed);
                CRASH(50)
                h.next.store(ready_chain, std::memory_order_relaxed);
                CRASH(51)
                ready_chain = off;
            } else {
                CRASH(51)
                h.word.store(kFreeWord, std::memory_order_relaxed);
                CRASH(52)
                h.next.store(free_chain, std::memory_order_relaxed);
                CRASH(53)
                free_chain = off;
            }
        }
        header_->free_head.store(make_head(free_chain, 0), std::memory_order_release);
        CRASH(54)
        header_->ready_head.store(make_head(ready_chain, 0), std::memory_order_release);
        CRASH(55)
        header_->ready_signal.store(0, std::memory_order_relaxed);
        CRASH(56)
        header_->ready_waiters.store(0, std::memory_order_relaxed);  // dead waiters may have left it nonzero
    }

private:
    ConcurrentArena(std::string name, MappedRegion region, std::size_t header_bytes,
                     std::size_t arena_header_bytes, std::size_t stride)
        : name_(std::move(name)),
          region_(std::move(region)),
          header_bytes_(header_bytes),
          arena_header_bytes_(arena_header_bytes),
          stride_(stride) {
        setRandom();
        refresh_pointers();
    }

    // True if pid p is dead. pids/dead/used are one scan's local memo, so a
    // scan over many blocks held by the same few processes costs a handful
    // of liveness checks (a kill() plus a /proc read each) rather than one
    // per block.
    static bool pid_dead(std::uint32_t p, std::uint32_t (&pids)[8], bool (&dead)[8], unsigned& used) {
        for (unsigned i = 0; i < used; ++i)
            if (pids[i] == p) return dead[i];
        CRASH(57)
        const bool d = !process_alive(static_cast<pid_t>(p));
        CRASH(58)
        if (used < 8) { pids[used] = p; dead[used] = d; ++used; }
        return d;
    }

    // True if word w is a block held (Allocating or Processing) by a pid
    // that is dead. Our own pid is never dead.
    static bool held_by_dead(std::uint32_t w, std::uint32_t (&pids)[8], bool (&dead)[8], unsigned& used) {
        const BlockState st = block_state(w);
        CRASH(59)
        if (st != BlockState::Allocating && st != BlockState::Processing) return false;
        CRASH(60)
        return block_pid(w) != self_pid() && pid_dead(block_pid(w), pids, dead, used);
    }

    void refresh_pointers() {
        header_ = reinterpret_cast<ConcurrentArenaHeader*>(region_.data());
        region_base_ = reinterpret_cast<std::byte*>(region_.data());
    }

    // Grows this process's own mapping if the backing object has been grown
    // further than what we have mapped. One atomic load + a compare.
    void ensure_mapped() {
        std::uint64_t needed = header_->backing_bytes.load(std::memory_order_acquire);
        CRASH(60)
        if (needed > region_.size()) {
            CRASH(61)
            region_.remap_to(needed);
            CRASH(62)
            refresh_pointers();
            CRASH(63)
        }
    }

    // idx is a byte offset from the start of the mapped region (see
    // shm_common.hpp note 1), not a block number.
    std::byte* block_base(BlockIndex idx) const noexcept { return region_base_ + idx; }
    ConcurrentBlockHeader& header_for(BlockIndex idx) const noexcept {
        return *reinterpret_cast<ConcurrentBlockHeader*>(block_base(idx));
    }
    void* payload_ptr(BlockIndex idx) const noexcept { return block_base(idx) + header_bytes_; }

    // Pops blocks off the free list until one can be claimed Free ->
    // Allocating(pid). A block whose claim fails is skipped (someone else
    // holds it: the list was stale). After block_count skips in a row the
    // list is dropped, which sends the caller to a rescan; that also ends
    // any cycle a stale link could form.
    BlockIndex pop_free() {
        const std::uint32_t mine = pack_block(BlockState::Allocating, self_pid());
        CRASH(64)
        std::uint32_t skips = 0;
        PackedHead old_head = header_->free_head.load(std::memory_order_acquire);
        for (;;) {
            BlockIndex idx = head_index(old_head);
            CRASH(65)
            if (idx == kNilIndex) return kNilIndex;
            // The head may be a block another process linked after growing;
            // the grow stored backing_bytes before linking, so this covers it.
            ensure_mapped();
            CRASH(66)
            ConcurrentBlockHeader& h = header_for(idx);
            CRASH(67)
            BlockIndex next = h.next.load(std::memory_order_acquire);
            CRASH(68)
            if (!header_->free_head.compare_exchange_weak(old_head, make_head(next, head_generation(old_head) + 1),
                                                           std::memory_order_acq_rel, std::memory_order_acquire)) {
                CRASH(69)
                continue;  // old_head was refreshed; retry
            }
            std::uint32_t expected = kFreeWord;
            if (h.word.compare_exchange_strong(expected, mine, std::memory_order_acq_rel, std::memory_order_acquire)) {
                CRASH(70)
                return idx;
            }
            CRASH(71)
            old_head = header_->free_head.load(std::memory_order_acquire);
            CRASH(72)
            if (++skips > header_->block_count.load(std::memory_order_relaxed)) {
                header_->free_head.compare_exchange_strong(old_head, make_head(kNilIndex, head_generation(old_head) + 1),
                                                           std::memory_order_acq_rel, std::memory_order_acquire);
                CRASH(73)
                return kNilIndex;
            }
        }
    }

    // The rescan, run when the free list is empty. Under GrowLock: links
    // every Free block (plus any block a dead pid was holding, freed first)
    // into a new list built privately and installed with one store. If it
    // found under 1/8 of the blocks free and auto_grow allows, it grows
    // (doubling, clamped to the ceiling) and links the new blocks too.
    // Returns false only when there is nothing to hand out. A kill anywhere
    // in here installs nothing; the next rescan starts over.
    bool refill(bool auto_grow) {
        header_->grow_lock.acquire();
        CRASH(74)
        try {
            if (head_index(header_->free_head.load(std::memory_order_acquire)) != kNilIndex) {
                CRASH(75)
                header_->grow_lock.release();
                CRASH(76)
                return true;  // someone else refilled while we waited
            }
            std::uint32_t n = header_->block_count.load(std::memory_order_acquire);
            ensure_mapped();
            CRASH(77)
            std::uint32_t pids[8];
            bool dead[8];
            unsigned used = 0;
            BlockIndex chain = kNilIndex;
            std::uint32_t found = 0;
            BlockIndex off = static_cast<BlockIndex>(arena_header_bytes_);
            for (std::uint32_t i = 0; i < n; ++i, off += static_cast<BlockIndex>(stride_)) {
                ConcurrentBlockHeader& h = header_for(off);
                CRASH(78)
                std::uint32_t w = h.word.load(std::memory_order_acquire);
                CRASH(79)
                if (w != kFreeWord) {
                    if (!held_by_dead(w, pids, dead, used)) continue;
                    CRASH(81)
                    if (!h.word.compare_exchange_strong(w, kFreeWord, std::memory_order_acq_rel,
                                                        std::memory_order_acquire)) continue;
                    CRASH(80)
                }
                CRASH(82)
                h.next.store(chain, std::memory_order_release);
                CRASH(83)
                chain = off;
                ++found;
            }
            const std::uint32_t max = max_blocks_for(arena_header_bytes_, stride_);
            CRASH(84)
            if (auto_grow && n < max && (found == 0 || std::uint64_t(found) * 8 < n)) {
                CRASH(85)
                const std::uint32_t target = n == 0 ? 1u : (n > max / 2 ? max : n * 2u);
                grow_locked(target);
                CRASH(86)
                for (std::uint32_t i = n; i < target; ++i, off += static_cast<BlockIndex>(stride_)) {
                    header_for(off).next.store(chain, std::memory_order_release);  // zero-filled: already Free
                    CRASH(87)
                    chain = off;
                }
            }
            if (chain == kNilIndex) {
                header_->grow_lock.release();
                CRASH(88)
                return false;
            }
            // The list is empty here and pops never touch an empty head, so a
            // plain store installs the new list without racing anyone.
            PackedHead old_head = header_->free_head.load(std::memory_order_relaxed);
            CRASH(89)
            header_->free_head.store(make_head(chain, head_generation(old_head) + 1), std::memory_order_release);
            CRASH(90)
        } catch (...) {
            header_->grow_lock.release();
            throw;
        }
        header_->grow_lock.release();
        CRASH(91)
        return true;
    }

    // Extends the object and publishes the new block_count. Caller holds
    // grow_lock. backing_bytes is stored before block_count, so anyone who
    // sees the new count also maps far enough.
    void grow_locked(std::uint32_t target_block_count) {
        if (target_block_count <= header_->block_count.load(std::memory_order_acquire)) return;
        std::size_t new_total_bytes =
            arena_header_bytes_ + static_cast<std::size_t>(target_block_count) * stride_;
        check_region_fits_in_32bit_offset(new_total_bytes, "ConcurrentArena::reserve");
        CRASH(92)
        grow_shm_object(name_, new_total_bytes);
        CRASH(93)
        header_->backing_bytes.store(new_total_bytes, std::memory_order_release);
        CRASH(94)
        ensure_mapped();
        CRASH(95)
        header_->block_count.store(target_block_count, std::memory_order_release);
    }

    // Walks a detached ready chain, claiming each Ready block for this
    // process. A block whose claim fails (taken by a healing scan, or a
    // stale link) is skipped; the walk is capped at block_count steps so a
    // stale cycle can't spin. Anything the walk misses is still Ready and
    // the next healing scan delivers it.
    std::vector<BlockIndex> claim_chain(BlockIndex cur) {
        std::vector<BlockIndex> out;
        ensure_mapped();
        CRASH(96)
        const std::uint32_t n = header_->block_count.load(std::memory_order_acquire);
        const std::uint32_t me = pack_block(BlockState::Processing, self_pid());
        CRASH(97)
        for (std::uint32_t steps = 0; cur != kNilIndex && steps < n; ++steps) {
            ConcurrentBlockHeader& h = header_for(cur);
            CRASH(98)
            BlockIndex next = h.next.load(std::memory_order_acquire);
            std::uint32_t expected = kReadyWord;
            CRASH(99)
            if (h.word.compare_exchange_strong(expected, me, std::memory_order_acq_rel, std::memory_order_acquire)) {
                CRASH(100)
                out.push_back(cur);
            }
            CRASH(101)
            cur = next;
        }
        sort_by_stamp(out);
        CRASH(102)
        return out;
    }

    // Publication order. Stamps are 32-bit and wrap, so compare by signed
    // difference. The chain is newest-first, so the common case is a
    // reversal that is then already sorted.
    void sort_by_stamp(std::vector<BlockIndex>& v) const {
        auto older = [this](BlockIndex a, BlockIndex b) {
            CRASH(103)
            return static_cast<std::int32_t>(header_for(a).stamp.load(std::memory_order_relaxed) -
                                             header_for(b).stamp.load(std::memory_order_relaxed)) < 0;
        };
        std::reverse(v.begin(), v.end());
        CRASH(104)
        if (!std::is_sorted(v.begin(), v.end(), older)) std::sort(v.begin(), v.end(), older);
    }

    std::string name_;
    MappedRegion region_;
    std::size_t header_bytes_ = 0;         // per-block header size (aligned)
    std::size_t arena_header_bytes_ = 0;   // ConcurrentArenaHeader size (aligned)
    std::size_t stride_ = 0;               // distance between blocks
    ConcurrentArenaHeader* header_ = nullptr;
    std::byte* region_base_ = nullptr;     // region_.data(); BlockIndex values are offsets from here
    std::chrono::steady_clock::time_point last_heal_{};  // this handle's last drain_by_scan()
};

}  // namespace shm
