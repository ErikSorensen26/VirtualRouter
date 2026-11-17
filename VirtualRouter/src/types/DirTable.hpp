/**
 * @file DirTable.hpp
 * @brief Flat longest-prefix-match table with 32-bit entries, a configurable root width and a configurable group stride.
 * @ingroup TYPES
 */

#ifndef DIR_TABLE_HPP
#define DIR_TABLE_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <sys/mman.h>

#if defined(__x86_64__) || defined(__i386__)
#define DIR_HAVE_X86 1
#include <immintrin.h>
#endif

#include <RCU.hpp>

namespace
{
/**
 * @brief Longest-prefix-match table that resolves a lookup with one array index (two for prefixes past /24).
 * @ingroup TYPES
 *
 * The first @p RootBits address bits index a flat root table directly. A prefix longer than that
 * hangs a group of 2^@p StrideBits entries off its root entry, one group per further stride, so a
 * 24-8 IPv4 table needs at most one group hop and a 16-8-8 table at most two. Every prefix is expanded ("leaf pushed") into
 * all the entries it covers at insert time, so the read path never compares prefix lengths and
 * never walks a tree: it is a chain of dependent array loads and nothing else.
 *
 * ## Architectural Role
 * Replaces the pointer-chasing @ref LPCTrie on the forwarding hot path. Every entry is a 32-bit
 * id chosen by the caller, not a pointer, which halves the root table against a 64-bit entry and
 * lets the bulk path gather eight entries per instruction. Id 0 means "no route". The caller maps
 * an id to its value (the FIB keeps a slot array), so a best-path change that rewrites the slot
 * needs no table update; only adding or removing a prefix touches entries.
 *
 * ## Lifecycle & Ownership
 * The root table, the group arena and their writer-only depth arrays are anonymous
 * lazily-committed mappings (@c MAP_NORESERVE), so an empty table costs address space but no
 * resident memory. Groups are carved out of the arena in creation order and never freed one at a
 * time; they live until @c clear or destruction. The table never interprets an id beyond its tag bit.
 *
 * ## Concurrency Model
 * Single writer, any number of lock-free readers. Entries are published with release stores
 * and read with acquire loads, so a reader sees a group only after it is fully built. A range
 * update is not atomic across entries: a concurrent lookup sees the old or new route per
 * address, never a torn one. Group memory is never unmapped while the table lives, so a reader
 * is always memory-safe; @c clear resets the arena, so a lookup that raced it may return a
 * stale or empty result for that one address.
 *
 * @warning Only one thread may call @c insert, @c erase or @c clear at a time.
 *
 * @tparam Addr        Unsigned address integer in host order with bit 0 as the top bit (@c uint32_t or @c __uint128_t).
 * @tparam RootBits    Address bits resolved by the root table. 24 gives DIR-24-8, 16 gives a 16-8-8 layout for IPv4.
 * @tparam StrideBits  Address bits resolved per group hop. The address width minus @p RootBits must be a multiple of it.
 *
 * @see LPCTrie
 */
template <typename Addr, uint32_t RootBits = 24, uint32_t StrideBits = 8>
class DirTable
{
    static_assert(sizeof(Addr) >= 4, "Addr must be at least 32 bits");
    static_assert(RootBits >= 1 && RootBits <= sizeof(Addr) * 8 && RootBits <= 31,
                  "RootBits must resolve at least 1 bit, no more than the address width, and fit a 32-bit gather index");
    static_assert(StrideBits >= 1 && StrideBits <= 16, "StrideBits must resolve 1 to 16 bits per group hop");
    static_assert((sizeof(Addr) * 8 - RootBits) % StrideBits == 0,
                  "address width minus RootBits must be an exact multiple of StrideBits");

public:
    using Id = uint32_t; ///< Caller-chosen route id stored in each entry; 0 means no route.

    static constexpr unsigned W         = sizeof(Addr) * 8; ///< Address width in bits.
    static constexpr unsigned ROOT_BITS = RootBits;         ///< Bits resolved by the root table.
    static constexpr unsigned STRIDE    = StrideBits;       ///< Bits resolved per group hop.
    static constexpr size_t   GROUP_SIZE = size_t{1} << StrideBits; ///< Entries in one group.
    static constexpr size_t   ROOT_SIZE = size_t{1} << ROOT_BITS; ///< Entries in the root table.
    static constexpr Id       MAX_ID    = 0x7FFFFFFFu;      ///< Largest usable id; bit 31 tags a group.
    static constexpr uint32_t MAX_GROUPS = 1u << 21;        ///< Groups the arena can hold; insert fails past this.

    DirTable()
    {
        root_      = static_cast<Slot*>(mapZeroed(ROOT_SIZE * sizeof(Slot)));
        rootDepth_ = static_cast<uint8_t*>(mapZeroed(ROOT_SIZE));
        groupE_    = static_cast<Slot*>(mapZeroed(size_t{MAX_GROUPS} * GROUP_SIZE * sizeof(Slot)));
        groupD_    = static_cast<uint8_t*>(mapZeroed(size_t{MAX_GROUPS} * GROUP_SIZE));
    }

    ~DirTable() noexcept
    {
        munmap(root_, ROOT_SIZE * sizeof(Slot));
        munmap(rootDepth_, ROOT_SIZE);
        munmap(groupE_, size_t{MAX_GROUPS} * GROUP_SIZE * sizeof(Slot));
        munmap(groupD_, size_t{MAX_GROUPS} * GROUP_SIZE);
    }

    DirTable(const DirTable&)            = delete;
    DirTable& operator=(const DirTable&) = delete;

    /**
     * @brief Longest-prefix-match lookup, the hot path.
     *
     * @param a  Destination address in host order.
     * @return The id of the longest covering prefix, or 0 when nothing covers @p a.
     */
    __attribute__((hot))
    Id lookup(Addr a) const noexcept
    {
        uint32_t e = root_[static_cast<size_t>(a >> (W - ROOT_BITS))].load(std::memory_order_acquire);
        if (e & GROUP_TAG) [[unlikely]]
            e = descend(e, a);
        if (e) [[likely]]
            return e;
        return defaultRoute_.load(std::memory_order_acquire);
    }

    /**
     * @brief Looks up @p n addresses back to back so the root loads overlap in the memory system.
     *
     * IPv4 tables use an AVX2 gather of eight root entries per instruction when the CPU has it.
     *
     * @param addrs  Destination addresses in host order, @p n of them.
     * @param out    Receives one id (0 for no route) per address, @p n of them.
     * @param n      Number of addresses.
     */
    __attribute__((hot))
    void lookupBulk(const Addr* addrs, Id* out, size_t n) const noexcept
    {
#if DIR_HAVE_X86
        if constexpr (sizeof(Addr) == 4)
        {
            static const bool haveAvx2 = cpuSupportsAvx2();
            if (haveAvx2)
            {
                lookupBulkAvx2(addrs, out, n);
                return;
            }
        }
#endif
        lookupBulkScalar(addrs, out, n);
    }

    /**
     * @brief Adds a prefix, or replaces the id of an existing one.
     *
     * @param pfx  Prefix address in host order; host bits are masked off.
     * @param len  Prefix length in bits, 0 to the address width.
     * @param id   Id to return for addresses this prefix wins; 1 to @ref MAX_ID.
     * @return True on success; false if @p len exceeds the address width, @p id is out of range,
     *         or the group arena is full. A failed insert leaves the table's routes unchanged.
     */
    bool insert(Addr pfx, uint8_t len, Id id)
    {
        if (len > W || id == 0 || id > MAX_ID) return false;
        pfx = maskTo(pfx, len);

        if (len == 0)
        {
            defaultRoute_.store(id, std::memory_order_release);
            return true;
        }

        Slot*    ents  = root_;
        uint8_t* deps  = rootDepth_;
        size_t   idx   = static_cast<size_t>(pfx >> (W - ROOT_BITS));
        unsigned covered = ROOT_BITS;

        while (len > covered)
        {
            const uint32_t g = ensureGroup(ents, deps, idx);
            if (g == NO_GROUP) return false;
            ents = groupSlots(g);
            deps = groupDepth(g);
            covered += StrideBits;
            idx = static_cast<size_t>((pfx >> (W - covered)) & (GROUP_SIZE - 1));
        }

        byLen_[len][pfx] = id;
        fill(ents, deps, idx, size_t{1} << (covered - len), id, len);
        return true;
    }

    /**
     * @brief Removes a prefix and hands its entries back to the next-longest covering prefix.
     *
     * @param pfx  Prefix address in host order; host bits are masked off.
     * @param len  Prefix length in bits.
     * @return True if the prefix existed and was removed.
     */
    bool erase(Addr pfx, uint8_t len)
    {
        if (len > W) return false;
        pfx = maskTo(pfx, len);

        if (len == 0)
            return defaultRoute_.exchange(0, std::memory_order_acq_rel) != 0;

        auto& bucket = byLen_[len];
        auto it = bucket.find(pfx);
        if (it == bucket.end()) return false;
        bucket.erase(it);

        Id      cover    = 0;
        uint8_t coverLen = 0;
        for (unsigned l = len - 1u; l >= 1u; --l)
        {
            auto jt = byLen_[l].find(maskTo(pfx, static_cast<uint8_t>(l)));
            if (jt != byLen_[l].end()) { cover = jt->second; coverLen = static_cast<uint8_t>(l); break; }
        }

        Slot*    ents  = root_;
        uint8_t* deps  = rootDepth_;
        size_t   idx   = static_cast<size_t>(pfx >> (W - ROOT_BITS));
        unsigned covered = ROOT_BITS;

        while (len > covered)
        {
            const uint32_t e = ents[idx].load(std::memory_order_relaxed);
            if (!(e & GROUP_TAG)) return true;
            const uint32_t g = e & ~GROUP_TAG;
            ents = groupSlots(g);
            deps = groupDepth(g);
            covered += StrideBits;
            idx = static_cast<size_t>((pfx >> (W - covered)) & (GROUP_SIZE - 1));
        }

        release(ents, deps, idx, size_t{1} << (covered - len), len, cover, coverLen);
        return true;
    }

    /**
     * @brief Removes every prefix and returns the table to empty.
     *
     * Root and group pages are dropped back to the kernel and the group arena restarts from its
     * first group. A lookup racing this call is memory-safe but may return no route or a stale id.
     */
    void clear() noexcept
    {
        defaultRoute_.store(0, std::memory_order_release);
        for (auto& m : byLen_) m.clear();

        madvise(root_, ROOT_SIZE * sizeof(Slot), MADV_DONTNEED);
        madvise(rootDepth_, ROOT_SIZE, MADV_DONTNEED);

        if (groupCount_ != 0)
        {
            madvise(groupE_, size_t{groupCount_} * GROUP_SIZE * sizeof(Slot), MADV_DONTNEED);
            madvise(groupD_, size_t{groupCount_} * GROUP_SIZE, MADV_DONTNEED);
            groupCount_ = 0;
        }
    }

private:
    using Slot = std::atomic<uint32_t>; ///< One table entry: 0 = empty, bit 31 set = group index, otherwise an id.
    static_assert(Slot::is_always_lock_free && sizeof(Slot) == 4, "entries must be plain 32-bit atomics");

    static constexpr uint32_t GROUP_TAG = 0x80000000u; ///< High bit marking an entry that holds a group index.
    static constexpr uint32_t NO_GROUP  = 0xFFFFFFFFu; ///< Returned by ensureGroup when the arena is full.

    struct AddrHash
    {
        size_t operator()(Addr a) const noexcept
        {
            uint64_t x = static_cast<uint64_t>(a);
            if constexpr (sizeof(Addr) > 8)
                x ^= static_cast<uint64_t>(a >> 64) * 0x9E3779B97F4A7C15ull;
            x += 0x9E3779B97F4A7C15ull;
            x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
            x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
            return static_cast<size_t>(x ^ (x >> 31));
        }
    };

    Slot*    groupSlots(uint32_t g) const noexcept { return groupE_ + size_t{g} * GROUP_SIZE; }
    uint8_t* groupDepth(uint32_t g) const noexcept { return groupD_ + size_t{g} * GROUP_SIZE; }

    static Addr maskTo(Addr a, uint8_t len) noexcept
    {
        if (len == 0) return Addr{0};
        if (len >= W) return a;
        return a & (~Addr{0} << (W - len));
    }

    static void* mapZeroed(size_t bytes)
    {
        void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) throw std::bad_alloc();
        return p;
    }

    /// Follows group entries until a leaf entry (an id or empty) is reached.
    __attribute__((always_inline))
    uint32_t descend(uint32_t e, Addr a) const noexcept
    {
        unsigned shift = W - ROOT_BITS;
        do
        {
            shift -= StrideBits;
            e = groupSlots(e & ~GROUP_TAG)[static_cast<size_t>((a >> shift) & (GROUP_SIZE - 1))].load(std::memory_order_acquire);
        } while (e & GROUP_TAG);
        return e;
    }

    /// Returns the index of the group under ents[idx], creating it from the entry's current id if there is none, or NO_GROUP if the arena is full.
    uint32_t ensureGroup(Slot* ents, uint8_t* deps, size_t idx)
    {
        const uint32_t cur = ents[idx].load(std::memory_order_relaxed);
        if (cur & GROUP_TAG) return cur & ~GROUP_TAG;
        if (groupCount_ >= MAX_GROUPS) return NO_GROUP;

        const uint32_t g = groupCount_++;
        Slot*    e = groupSlots(g);
        uint8_t* d = groupDepth(g);
        for (size_t i = 0; i < GROUP_SIZE; ++i) e[i].store(cur, std::memory_order_relaxed);
        std::memset(d, deps[idx], GROUP_SIZE);
        ents[idx].store(GROUP_TAG | g, std::memory_order_release);
        return g;
    }

    /// Writes @p id into every entry of the range whose current prefix is no longer than @p len, descending into groups.
    void fill(Slot* ents, uint8_t* deps, size_t first, size_t count, Id id, uint8_t len)
    {
        for (size_t i = first; i < first + count; ++i)
        {
            const uint32_t cur = ents[i].load(std::memory_order_relaxed);
            if (cur & GROUP_TAG)
            {
                const uint32_t g = cur & ~GROUP_TAG;
                fill(groupSlots(g), groupDepth(g), 0, GROUP_SIZE, id, len);
            }
            else if (deps[i] <= len)
            {
                ents[i].store(id, std::memory_order_release);
                deps[i] = len;
            }
        }
    }

    /// Rewrites every entry in the range owned by a prefix of length @p len to the covering id @p id of length @p coverLen.
    void release(Slot* ents, uint8_t* deps, size_t first, size_t count, uint8_t len, Id id, uint8_t coverLen)
    {
        for (size_t i = first; i < first + count; ++i)
        {
            const uint32_t cur = ents[i].load(std::memory_order_relaxed);
            if (cur & GROUP_TAG)
            {
                const uint32_t g = cur & ~GROUP_TAG;
                release(groupSlots(g), groupDepth(g), 0, GROUP_SIZE, len, id, coverLen);
            }
            else if (deps[i] == len)
            {
                ents[i].store(id, std::memory_order_release);
                deps[i] = coverLen;
            }
        }
    }

    void lookupBulkScalar(const Addr* addrs, Id* out, size_t n) const noexcept
    {
        constexpr size_t BLOCK = 16;
        uint32_t first[BLOCK];
        for (size_t base = 0; base < n; base += BLOCK)
        {
            const size_t m = (n - base < BLOCK) ? n - base : BLOCK;
            for (size_t i = 0; i < m; ++i)
                first[i] = root_[static_cast<size_t>(addrs[base + i] >> (W - ROOT_BITS))].load(std::memory_order_acquire);
            for (size_t i = 0; i < m; ++i)
            {
                uint32_t e = first[i];
                if (e & GROUP_TAG) [[unlikely]]
                    e = descend(e, addrs[base + i]);
                out[base + i] = e ? e : defaultRoute_.load(std::memory_order_acquire);
            }
        }
    }

#if DIR_HAVE_X86
    static bool cpuSupportsAvx2() noexcept
    {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2");
    }

    /// IPv4 only: gathers eight root entries per instruction, then resolves groups and the default route per lane.
    __attribute__((target("avx2"), hot))
    void lookupBulkAvx2(const Addr* addrs32, Id* out, size_t n) const noexcept
    {
        const uint32_t* addrs = reinterpret_cast<const uint32_t*>(addrs32);
        constexpr int ROOT_SHIFT = static_cast<int>(W - ROOT_BITS);

        size_t i = 0;
        for (; i + 8 <= n; i += 8)
        {
            const __m256i a   = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(addrs + i));
            const __m256i idx = _mm256_srli_epi32(a, ROOT_SHIFT);
            const __m256i e   = _mm256_i32gather_epi32(reinterpret_cast<const int*>(root_), idx, 4);
            alignas(32) uint32_t buf[8];
            _mm256_store_si256(reinterpret_cast<__m256i*>(buf), e);

            for (int j = 0; j < 8; ++j)
            {
                uint32_t v = buf[j];
                if (v & GROUP_TAG) [[unlikely]]
                    v = descend(v, addrs[i + j]);
                out[i + j] = v ? v : defaultRoute_.load(std::memory_order_acquire);
            }
        }
        for (; i < n; ++i)
            out[i] = lookup(addrs[i]);
    }
#endif

    Slot*    root_      = nullptr; ///< 2^24 entries, lazily committed.
    uint8_t* rootDepth_ = nullptr; ///< Writer-only prefix length owning each root entry.
    Slot*    groupE_    = nullptr; ///< Group arena: MAX_GROUPS x GROUP_SIZE entries, lazily committed.
    uint8_t* groupD_    = nullptr; ///< Writer-only prefix length owning each group entry, parallel to groupE_.
    uint32_t groupCount_ = 0;      ///< Writer-only count of groups handed out so far.

    std::atomic<Id> defaultRoute_{0}; ///< The /0 route, kept aside so it never expands over 2^24 entries.

    std::unordered_map<Addr, Id, AddrHash> byLen_[W + 1]; ///< Writer-only exact prefixes per length, used to find the covering prefix on erase.
};

} // namespace

#endif // DIR_TABLE_HPP
