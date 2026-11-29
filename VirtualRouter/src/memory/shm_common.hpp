#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE  // mremap() is a Linux/glibc extension, not POSIX.
#endif
//
// shm_common.hpp
//
// Shared primitives used by both shared-memory arena types:
//   - ConcurrentArena   (multi-process/thread lock-free pool: free-list +
//                        "ready" work queue, signaled via futex)
//   - SnapshotArena     (single-writer, many-reader pre-allocated pool with
//                        per-block keys, no in-band GC — recovered by a
//                        startup scan instead)
//
// =====================================================================
// DESIGN NOTES / ASSUMPTIONS MADE WHERE THE SPEC LEFT THINGS OPEN
// =====================================================================
// These are called out here, in one place, because they are load-bearing
// correctness decisions, not style choices.
//
// 1. NIL sentinel: kNilIndex is 0 — but BlockIndex itself is NOT a
//    sequential block number (0, 1, 2, ...); it's a byte OFFSET from the
//    start of the mapped region, matching the original spec's own words
//    ("the first 32 bits will store the memory offset"), not an
//    internal numbering scheme layered on top of it. That choice is what
//    makes 0 safe to use as "no block" for free, with nothing reserved
//    and no capacity lost: offset 0 always falls inside the arena's own
//    header (ConcurrentArenaHeader / SnapshotArenaHeader), which has a
//    nonzero size by construction, so no real block's payload can ever
//    legitimately sit at offset 0 — there is nothing to collide with.
//    (The earlier, sequential-index version of this library did have
//    exactly that collision, which is why this changed.)
//
//    The one real consequence: since an offset has to fit in a 32-bit
//    BlockIndex, the total mapped region — header plus every block,
//    including however far reserve() has grown it — is capped at 4 GiB.
//    create() and reserve() check this explicitly and throw rather than
//    silently wrapping. A sequential block *count* has no such cap on
//    its own; this one is a direct, deliberate tradeoff for getting a
//    free, zero-cost nil sentinel, not an incidental limitation.
//
//    One more consequence worth knowing, not hiding: a caller that
//    passes a bogus offset (not actually block-aligned, or out of range)
//    gets undefined behavior, exactly as it would with a bogus array
//    index — this is not checked on the hot path in either scheme, by
//    design, consistent with this being built for a 10M-pps-philosophy
//    router rather than a general-purpose, defensively-checked
//    allocator. Offsets are opaque handles `allocate()`/`begin_write()`
//    hand back; nothing about calling code should ever need to compute
//    or interpret one directly.
//
// 2. ABA protection on free_head / ready_head: the spec describes a plain
//    "read head, read next, swap head to next" sequence, which is unsafe
//    under real concurrency (lost-push/lost-pop races, and ABA: a stalled
//    popper's stale read of "next" becomes valid again after the same
//    index cycles through free -> alloc -> free). Both arenas use a CAS
//    retry loop, and head words are 64 bits: low 32 = index, high 32 = a
//    generation counter bumped on every push. The generation lives in the
//    *head* word, not per block, so the "zero extra per-block overhead"
//    free-list design still holds.
//
// 3. Per-block metadata placement: a small fixed header immediately before
//    each block's payload (not a separate parallel metadata table).
//    ConcurrentArena's list link lives in that header too, not in the
//    payload: its free list is rebuilt by rescanning, and a rescan must
//    never write into payload bytes a racing holder may be filling, nor
//    let a stale link be read out of user data. At 16-byte alignment the
//    header costs the same either way.
//
// 4. Owner id: the caller passes its own id in at attach time (assigned by
//    whatever parent/core process already manages it). The arena neither
//    allocates nor registers ids; it is stored per block purely as an
//    optional recovery/debugging filter.
//
// 5. "Replacing" a slot that already holds a valid, published block does
//    not appear in either final design — see each arena's own header
//    comment. That is a different, additional primitive from what is
//    built here if it's ever needed.
//
// 6. Resizing (added after the first pass, per explicit request): both
//    arenas can grow their block count at runtime. This is GROW-ONLY.
//    Shrinking a live lock-free, multi-process structure safely requires
//    a quiescence/epoch guarantee ("nobody anywhere still holds a
//    reference to the blocks being removed") that nothing in the original
//    spec provides, and silently faking that guarantee is exactly the
//    kind of assumption that causes memory corruption — so it is left
//    out, not silently approximated. Growing is safe here specifically
//    *because* the whole design already addresses blocks by index/offset,
//    never by raw pointer: growing the backing shared-memory object and
//    remapping it locally (via mremap) can move the mapping's base
//    address in a given process without invalidating anything, since no
//    index anywhere encodes an address.
//
//    What growing does NOT make safe: a raw `void*`/pointer this library
//    hands back from a payload accessor. That pointer is only valid in
//    the calling process, only until the next call into this same arena
//    object that might trigger a grow (reserve(), or allocate()/
//    begin_write() with auto-grow enabled) — such a call can mremap the
//    region to a new base address, stranding any pointer taken from the
//    old one. Copy data out, or re-fetch the pointer afterward; don't
//    hold one across a call that can grow.
//
//    Growth is deliberately NOT on the allocate()/begin_write() hot path
//    by default: it involves a cross-process lock, a syscall to extend
//    the object, and (for ConcurrentArena) a rescan that links the new
//    blocks into the free list — all fine for an occasional, deliberate
//    capacity bump, all wrong for something that might happen inside a
//    per-packet allocation in a 10M-pps-philosophy router. Call reserve()
//    explicitly from a control-plane path; pass auto_grow=true to
//    allocate()/begin_write() only where an occasional latency outlier on
//    exhaustion is actually acceptable.
// =====================================================================

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sched.h>
#include <stdexcept>
#include <string>
#include <utility>

#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <random>
#include <iostream>

// Highest CRASH(N) number: 1-104 are in concurrent_arena.hpp, 105 and up in snapshot_arena.hpp.
inline constexpr int kCrashPointCount = 135;

// 0 = crashes off, -1 = crash at one point chosen at random, N > 0 = crash only at point N.
inline volatile std::atomic<int> rvalue = 0;

inline void setRandom()
{
    if (rvalue.load() == 0)
    {
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<int> dist(1, kCrashPointCount);
        rvalue.store(dist(gen));
        std::cout << "crash point " << rvalue << std::endl;
    }
}

// The process the tests run in. Crash points never fire there: it has to survive to check that the others recovered.
inline const pid_t crashRunnerPid = ::getpid();

// A real death, not a throw: a throw unwinds, runs the catch (...) blocks that release grow_lock, and gtest reports it as a
// failure, none of which a killed process does.
inline void crash(int v)
{
    if (v == rvalue.load() && ::getpid() != crashRunnerPid)
    {
        std::cout << "---------------------------- CRASH: '" << rvalue.load() << "' pid " << ::getpid() << " ------------------------------------" << std::endl;
        rvalue.store(100000);
        // throw std::runtime_error("crash");
        ::raise(SIGKILL);
    }
}

#define CRASH(N) \
    crash(N);

namespace shm {

// A byte offset from the start of the mapped region — NOT a sequential
// block number. See design note 1 above for why: this is what lets 0
// double as "no block" for free, since offset 0 always falls inside the
// arena's own header, never inside a real block.
using BlockIndex = std::uint32_t;

// No real block is ever at this offset (it's inside the header); this is
// "no block" wherever it appears (free_head, ready_head, next_free,
// next_ready, and the public "not found"/"pool exhausted" return value).
inline constexpr BlockIndex kNilIndex = 0;

// A free-list / ready-list head: low 32 bits = index (or kNilIndex),
// high 32 bits = generation counter. Packed into one atomic so a single
// compare_exchange covers both the index change and the ABA guard.
using PackedHead = std::uint64_t;

// With kNilIndex == 0, this is just the all-zero 64-bit pattern — which
// is exactly what a freshly ftruncate'd (zero-filled) shared-memory
// segment already contains, with no explicit initialization required.
inline constexpr PackedHead kEmptyHead =
    (static_cast<PackedHead>(0) << 32) | kNilIndex;

inline BlockIndex head_index(PackedHead h) noexcept {
    return static_cast<BlockIndex>(h & 0xFFFFFFFFu);
}

inline std::uint32_t head_generation(PackedHead h) noexcept {
    return static_cast<std::uint32_t>(h >> 32);
}

inline PackedHead make_head(BlockIndex idx, std::uint32_t generation) noexcept {
    return (static_cast<PackedHead>(generation) << 32) |
           static_cast<PackedHead>(idx);
}

// These two are claims this library's correctness actually depends on,
// not just performance hopes — checked at compile time rather than
// asserted in a comment. If either ever fails on some future target, the
// free-list/ready-list CAS loops would silently fall back to a
// library-internal mutex (per the standard's own fallback for
// non-lock-free atomics), which is not what "lock-free" means here and
// would need to be re-evaluated, not just re-approved.
static_assert(std::atomic<PackedHead>::is_always_lock_free,
              "ConcurrentArena's free_head/ready_head CAS loops require a native lock-free 64-bit atomic");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "GrowLock and the futex signal word require a native lock-free 32-bit atomic");

// Returns true if a process with this pid currently exists. kill(pid, 0)
// sends no signal; it only asks the kernel whether the pid is valid and
// visible to us. EPERM means "exists, but I can't signal it" — that still
// means alive, so it's treated as such; ESRCH is the only "really gone"
// answer. Every process attaching to one of these arenas is assumed to
// run as the same user (true for a single router's own module
// processes), so EPERM should not come up in practice, but the fail-safe
// direction (treat anything except a confirmed ESRCH as "still alive")
// is kept regardless.
// A zombie (exited, not yet reaped by its parent) still answers kill(pid,
// 0) with success, so it is also checked in /proc: a crashed holder whose
// parent hasn't reaped it yet must count as dead, or it wedges growth
// until the reap. Anything unreadable falls back to "alive" (fail safe).
inline bool process_alive(pid_t pid) noexcept {
    if (pid <= 0) return false;
    // return ::kill(pid, 0) == 0 || errno != ESRCH;
    if (::kill(pid, 0) != 0 && errno == ESRCH) return false;
    char path[32];
    std::snprintf(path, sizeof path, "/proc/%d/stat", static_cast<int>(pid));
    int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return true;
    char buf[512];
    ssize_t n = ::read(fd, buf, sizeof buf - 1);
    ::close(fd);
    if (n <= 0) return true;
    buf[n] = '\0';
    const char* p = std::strrchr(buf, ')');  // comm may contain spaces/parens; state follows the last ')'
    return !(p && p[1] == ' ' && (p[2] == 'Z' || p[2] == 'X'));
}

// This process's pid, without a syscall per call (glibc no longer caches
// getpid()). The cache is cleared in every forked child, so a child never
// stamps blocks with its parent's pid.
inline std::uint32_t self_pid() noexcept {
    static std::atomic<std::uint32_t> cached{0};
    static const int registered =
        ::pthread_atfork(nullptr, nullptr, [] { cached.store(0, std::memory_order_relaxed); });
    (void)registered;
    std::uint32_t p = cached.load(std::memory_order_relaxed);
    if (p == 0) {
        p = static_cast<std::uint32_t>(::getpid());
        cached.store(p, std::memory_order_relaxed);
    }
    return p;
}

// -----------------------------------------------------------------------
// A cross-process lock used ONLY to serialize growth (reserve()). Never
// held on the alloc/free/mark_ready hot path — those stay lock-free.
// ftruncate() has no atomic "grow to at least N" primitive, so something
// has to serialize concurrent growers, or one process's truncate can race
// ahead of / behind another's.
//
// A plain spinlock has one serious problem for this specific job: if the
// holder dies mid-grow (the exact fault scenario this whole library
// exists to survive), a plain spinlock wedges every future reserve()
// call forever, on an arena that is otherwise still perfectly healthy —
// trading a narrow, already-handled corruption risk for an unbounded
// liveness bug. So this lock also records its holder's pid, and a stuck
// acquire() checks whether that pid is still alive before continuing to
// wait; if it is not, the lock is treated as abandoned and reclaimed.
//
// State is a single atomic 64-bit word — low 32 bits = holder pid (0 =
// unlocked), high 32 bits = a generation counter bumped on every
// acquire/release/reclaim — not a separate flag plus a separate pid
// field. An earlier version of this lock used two separate atomics and
// had a real bug as a result: its reclaim step was a CAS that only
// checked "is the flag still 1", not "is it still THIS SAME dead
// holder's claim". Two waiters that both diagnosed the same dead holder
// could interleave so that the second one's reclaim-CAS fired *after* the
// first had already reclaimed and a third process had legitimately
// re-acquired — clearing that third process's live lock out from under
// it, because a bare flag value can't tell "abandoned by A" apart from
// "freshly and legitimately held by B". That is the exact ABA shape
// free_head/ready_head were built to avoid, reintroduced here by not
// reusing that same packed-word pattern. Packing (pid, generation)
// together and reclaiming via a single CAS on the *exact* pair fixes it:
// the reclaim can only succeed against the precise state it diagnosed,
// so any legitimate change in between — a real release, another
// reclaimer, a fresh acquire — makes it fail and retry against the
// current value instead of clobbering it.
//
// What's left is the same pid-reuse edge case as before, now correctly
// scoped to just that: if the dead holder's pid gets recycled by an
// unrelated process before this check runs, the lock looks "still
// legitimately held" for a bit longer, delaying growth, not corrupting
// it (the unsafe direction — reclaiming a lock whose holder is genuinely
// alive — still requires process_alive() to misreport a live pid as
// dead, which it does not). Not a mathematical guarantee; a reasonable
// bound for processes that aren't churning through forks/exits in the
// narrow window after a crash.
// -----------------------------------------------------------------------
class GrowLock {
public:
    void acquire() noexcept {
        std::uint64_t word = state_.load(std::memory_order_acquire);
        // process_alive() costs a kill() plus a /proc read, so a waiter on a
        // live holder only re-checks liveness every 64 spins.
        unsigned spins = 0;
        for (;;) {
            std::uint32_t holder = holder_pid(word);
            if (holder == 0) {
                std::uint64_t desired = pack(static_cast<std::uint32_t>(::getpid()), generation(word) + 1);
                if (state_.compare_exchange_weak(word, desired, std::memory_order_acq_rel,
                                                  std::memory_order_acquire)) {
                    return;  // acquired
                }
                continue;  // word was refreshed to the current value; retry
            }
            // if (!process_alive(static_cast<pid_t>(holder))) {
            if ((spins++ & 63) == 0 && !process_alive(static_cast<pid_t>(holder))) {
                // Reclaim ONLY this exact (pid, generation) pair. If
                // anything has changed it since we read `word` — a real
                // release, another reclaimer, a fresh acquire — this CAS
                // simply fails and we retry against the fresh value,
                // rather than blindly clearing whatever is there now.
                // Reclaims straight into our own hold: clearing first and
                // re-acquiring on the next pass left a window for another
                // waiter to slip in, and on success the old code retried
                // against the stale `word` for one wasted iteration.
                // std::uint64_t cleared = pack(0, generation(word) + 1);
                std::uint64_t desired = pack(static_cast<std::uint32_t>(::getpid()), generation(word) + 1);
                if (state_.compare_exchange_weak(word, desired, std::memory_order_acq_rel,
                                                  std::memory_order_acquire)) {
                    return;
                }
                continue;
            }
            ::sched_yield();
            word = state_.load(std::memory_order_acquire);
        }
    }

    void release() noexcept {
        std::uint64_t word = state_.load(std::memory_order_relaxed);
        state_.store(pack(0, generation(word) + 1), std::memory_order_release);
    }

    // Unconditionally clears the lock, bypassing even the pid-liveness
    // check. NOT safe to call while any other process might legitimately
    // hold it — this exists only for use from inside a
    // startup_recover()/rebuild_index() pass, where the caller has
    // already guaranteed (by contract, see each arena's comment) that no
    // other process is concurrently touching the arena at all. Kept as a
    // belt-and-suspenders alongside the pid-liveness check above (not a
    // substitute for it — the liveness check is what makes a *live*
    // system self-heal without needing a full restart at all).
    void force_clear() noexcept {
        std::uint64_t word = state_.load(std::memory_order_relaxed);
        state_.store(pack(0, generation(word) + 1), std::memory_order_release);
    }

private:
    static std::uint32_t holder_pid(std::uint64_t w) noexcept {
        return static_cast<std::uint32_t>(w & 0xFFFFFFFFu);
    }
    static std::uint32_t generation(std::uint64_t w) noexcept {
        return static_cast<std::uint32_t>(w >> 32);
    }
    static std::uint64_t pack(std::uint32_t pid, std::uint32_t gen) noexcept {
        return (static_cast<std::uint64_t>(gen) << 32) | pid;
    }

    std::atomic<std::uint64_t> state_{0};
};

// Grows the POSIX shared-memory object named `name` so it is at least
// `min_size` bytes, without ever shrinking it. Reopens by name rather than
// requiring the original fd (any process can do this). Callers are
// responsible for holding a GrowLock (or otherwise serializing) around
// this — see the comment on GrowLock for why.
inline void grow_shm_object(const std::string& name, std::size_t min_size) {
    int fd = ::shm_open(name.c_str(), O_RDWR, 0600);
    if (fd < 0) {
        throw std::runtime_error("shm_open(grow) failed for '" + name +
                                  "': " + std::strerror(errno));
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        int err = errno;
        ::close(fd);
        throw std::runtime_error("fstat failed for '" + name +
                                  "': " + std::strerror(err));
    }
    // Re-checked immediately before the syscall: if another process already
    // grew past min_size, this is a safe no-op rather than a shrink.
    // posix_fallocate instead of ftruncate: on tmpfs a truncate-extended
    // object is sparse, and when /dev/shm is full the first touch of a new
    // page is a SIGBUS in whatever hot path touched it. Allocating up front
    // turns that into an ENOSPC exception here, at grow time. Cost: the new
    // pages are committed now rather than on first touch.
    if (static_cast<std::size_t>(st.st_size) < min_size) {
        // if (::ftruncate(fd, static_cast<off_t>(min_size)) != 0) {
        if (int err = ::posix_fallocate(fd, st.st_size,
                                         static_cast<off_t>(min_size) - st.st_size); err != 0) {
            ::close(fd);
            throw std::runtime_error("ftruncate(grow) failed for '" + name +
                                      "': " + std::strerror(err));
        }
    }
    ::close(fd);
}

// -----------------------------------------------------------------------
// A tiny RAII wrapper around a POSIX shared-memory mapping. Both arenas
// use this to get a raw region; they lay their own headers and block
// arrays out inside it.
// -----------------------------------------------------------------------
class MappedRegion {
public:
    MappedRegion() = default;

    MappedRegion(const MappedRegion&) = delete;
    MappedRegion& operator=(const MappedRegion&) = delete;

    MappedRegion(MappedRegion&& other) noexcept { *this = std::move(other); }
    MappedRegion& operator=(MappedRegion&& other) noexcept {
        if (this != &other) {
            unmap();
            base_ = other.base_;
            size_ = other.size_;
            other.base_ = nullptr;
            other.size_ = 0;
        }
        return *this;
    }

    ~MappedRegion() { unmap(); }

    // Creates (or truncates) a POSIX shared-memory object named `name`,
    // sizes it to `size_bytes`, zero-fills it (POSIX guarantees a freshly
    // truncated/extended shm object reads as zero past old EOF) and maps
    // it read-write.
    //
    // An existing object of the same name is unlinked first, not truncated:
    // O_TRUNC zeroed the pages under every peer still mapping the old arena,
    // wiping its live state. Peers keep the old (now nameless) object.
    static MappedRegion create(const std::string& name, std::size_t size_bytes) {
        // int fd = ::shm_open(name.c_str(), O_CREAT | O_RDWR | O_TRUNC, 0600);
        ::shm_unlink(name.c_str());
        int fd = ::shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
        if (fd < 0) {
            throw std::runtime_error("shm_open(create) failed for '" + name +
                                      "': " + std::strerror(errno));
        }
        // if (::ftruncate(fd, static_cast<off_t>(size_bytes)) != 0) {
        if (int err = ::posix_fallocate(fd, 0, static_cast<off_t>(size_bytes)); err != 0) {
            ::close(fd);
            ::shm_unlink(name.c_str());  // don't leave a half-made object behind
            throw std::runtime_error("ftruncate failed for '" + name +
                                      "': " + std::strerror(err));
        }
        return map(fd, name, size_bytes);
    }

    // Maps an existing segment read-write at whatever size it currently
    // is (queried via fstat — no need for the caller to already know it,
    // which matters once the segment can grow after creation).
    static MappedRegion attach(const std::string& name) {
        int fd = ::shm_open(name.c_str(), O_RDWR, 0600);
        if (fd < 0) {
            throw std::runtime_error("shm_open(attach) failed for '" + name +
                                      "': " + std::strerror(errno));
        }
        struct stat st{};
        if (::fstat(fd, &st) != 0) {
            int err = errno;
            ::close(fd);
            throw std::runtime_error("fstat failed for '" + name +
                                      "': " + std::strerror(err));
        }
        return map(fd, name, static_cast<std::size_t>(st.st_size));
    }

    // Removes the underlying shared-memory object from the system. Call
    // this once, from whichever process is responsible for final teardown
    // (existing mappings in other processes remain valid until they unmap).
    static void destroy(const std::string& name) { ::shm_unlink(name.c_str()); }

    // Extends THIS process's own mapping to at least new_size bytes, by
    // mremap'ing in place or, if the kernel can't extend in place, moving
    // it (MREMAP_MAYMOVE). On Linux, mremap() keys the mapping by its
    // current (addr, length), so this is always safe to call even if some
    // other process has already grown the underlying file further than
    // new_size — it only ever grows THIS mapping, never shrinks it.
    // Invalidates any raw pointer previously taken into this mapping if
    // the address moves; see the file-level comment on resizing.
    void remap_to(std::size_t new_size) {
        if (new_size <= size_) return;
        void* new_addr = ::mremap(base_, size_, new_size, MREMAP_MAYMOVE);
        if (new_addr == MAP_FAILED) {
            throw std::runtime_error("mremap failed while growing mapping");
        }
        base_ = new_addr;
        size_ = new_size;
    }

    void* data() const noexcept { return base_; }
    std::size_t size() const noexcept { return size_; }

private:
    static MappedRegion map(int fd, const std::string& name, std::size_t size_bytes) {
        void* addr = ::mmap(nullptr, size_bytes, PROT_READ | PROT_WRITE,
                             MAP_SHARED, fd, 0);
        int err = errno;
        ::close(fd);  // fd is not needed once mmap'd
        if (addr == MAP_FAILED) {
            throw std::runtime_error("mmap failed for '" + name +
                                      "': " + std::strerror(err));
        }
        MappedRegion region;
        region.base_ = addr;
        region.size_ = size_bytes;
        return region;
    }

    void unmap() noexcept {
        if (base_ != nullptr) {
            ::munmap(base_, size_);
            base_ = nullptr;
            size_ = 0;
        }
    }

    void* base_ = nullptr;
    std::size_t size_ = 0;
};

// Rounds `value` up to the next multiple of `alignment` (alignment must be
// a power of two). Used to keep each block's payload naturally aligned
// after its fixed header.
inline std::size_t align_up(std::size_t value, std::size_t alignment) noexcept {
    return (value + (alignment - 1)) & ~(alignment - 1);
}

// The 4 GiB ceiling that comes directly from addressing blocks by a
// 32-bit byte offset (see design note 1). create() and reserve() in both
// arenas call this rather than silently letting a too-large request wrap.
inline void check_region_fits_in_32bit_offset(std::uint64_t total_bytes, const char* who) {
    if (total_bytes > std::numeric_limits<BlockIndex>::max()) {
        throw std::invalid_argument(
            std::string(who) +
            ": requested arena size exceeds the 4 GiB ceiling imposed by using a "
            "32-bit byte offset as the block handle (see shm_common.hpp design note 1)");
    }
}

// Validates create()'s geometry before any of it is used. Without this,
// alignment 0 or a non-power-of-two made align_up() return garbage (a stride
// of 0 put every block at the same offset), and a payload near SIZE_MAX
// overflowed align_up() to a tiny stride that then passed the 4 GiB check.
// Alignment is raised to at least 8 so the 64-bit atomics in block headers
// are never split across a cache line, and capped at a page because the
// mapping itself is only page aligned.
inline std::size_t checked_alignment(std::size_t payload_size, std::size_t payload_alignment,
                                     const char* who) {
    if (payload_alignment == 0 || (payload_alignment & (payload_alignment - 1)) != 0 ||
        payload_alignment > 4096) {
        throw std::invalid_argument(std::string(who) + ": alignment must be a power of two <= 4096");
    }
    if (payload_size == 0 || payload_size > (std::size_t{1} << 31)) {
        throw std::invalid_argument(std::string(who) + ": payload_size must be in [1, 2 GiB]");
    }
    return payload_alignment < 8 ? 8 : payload_alignment;
}

// Largest block count whose region still fits the 32-bit offset ceiling.
// Used to clamp auto-grow doubling, which used to throw at the ceiling
// instead of growing as far as it could and then reporting exhaustion.
inline std::uint32_t max_blocks_for(std::uint64_t arena_header_bytes, std::uint64_t stride) noexcept {
    std::uint64_t room = std::numeric_limits<BlockIndex>::max() - arena_header_bytes;
    std::uint64_t n = room / stride;
    return n > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max()
                                                         : static_cast<std::uint32_t>(n);
}

}  // namespace shm
