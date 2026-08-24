/**
 * @file LpcTrie.hpp
 * @brief Level-Compressed Patricia Trie for high-performance IP longest-prefix-match.
 */

#ifndef LPC_TRIE_HPP
#define LPC_TRIE_HPP

#include <atomic>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <RCU.hpp>
#include <NetworkSpan.hpp>
#include <ByteUtils.hpp>

namespace types
{
/**
 * @brief Level-Compressed Patricia Trie (LC-Trie) for IP prefix lookup with
 *        configurable stride width and optional RCU-based safe reclamation.
 * @ingroup TYPES
 *
 * The LC-Trie extends a standard Patricia trie by consuming @c S bits per
 * level (the "stride") rather than one bit at a time. Each node fans out to
 * at most 2^S children, dramatically reducing tree depth at the cost of
 * slightly wider nodes. Path compression (skip bits) collapses runs of
 * single-child levels so that empty subtrees never appear in the tree.
 *
 * Each node keeps a sorted array of all prefixes that terminate within its
 * stride window. The best-match pointer cached on each node accelerates
 * the common fast path: a single atomic load reveals the longest covering
 * prefix in the entire subtree if the caller only needs that result.
 *
 * Children are stored in one of two modes, promoted automatically past a
 * threshold of @c SPARSE_CAP:
 *  - **Sparse** (default): up to SPARSE_CAP pairs inline, no heap allocation.
 *  - **Dense**: full heap pointer array, one-way promotion once SPARSE_CAP
 *    is exceeded.
 *
 * ## Architectural Role
 * LPCTrie is the primary forwarding lookup structure used by the FIB for both
 * IPv4 (N=4, T=NextHopEntry) and IPv6 (N=16). It is faster than
 * @ref RadixTree for read-heavy workloads because its stride reduces the
 * average number of pointer chases per lookup.
 *
 * ## Lifecycle & Ownership
 * Constructed empty. @c insert takes a raw pointer @c T* — the caller retains
 * ownership of the pointed-to object. @c clear destroys all nodes but does
 * not free the objects pointed to by @c T*. @c erase unlinks a prefix entry
 * and prunes empty nodes; again, the pointed-to @c T is not deleted.
 *
 * ## Concurrency Model
 * Single writer, multiple concurrent readers. When @c useRCU is @c true,
 * retired nodes are deferred through @ref utils::RCU::retire so that readers
 * holding a read-side critical section never observe freed node memory. The
 * sparse-to-dense promotion allocates a new `ChildArray`, copies the sparse
 * entries into it under the writer's exclusive access, then publishes the
 * array pointer with a release store; a concurrent reader either sees the
 * old (still-valid, still-complete) sparse slots or the new dense array,
 * never a half-migrated state. The @c best atomic on each node is updated
 * with release semantics so that readers always see a valid (possibly
 * stale) best-match pointer.
 *
 * @warning Only one thread may call @c insert, @c erase, or @c clear at a
 *          time. Concurrent writes corrupt the child-pointer arrays.
 *
 * @tparam N       Address width in bytes. Must be >= 1.
 *                 Use 4 for IPv4, 16 for IPv6.
 * @tparam T       Value type. The trie stores @c T* pointers; the caller owns
 *                 the pointed-to objects. Must be a complete type at instantiation.
 * @tparam S       Stride in bits per trie level. Must be in [1, 8].
 *                 Higher values reduce lookup depth but increase per-node size.
 *                 Defaults to 8 (256-way fanout per level).
 * @tparam useRCU  When @c true, node reclamation is deferred through
 *                 @ref utils::RCU::retire. When @c false, nodes are deleted
 *                 immediately and the caller must ensure no readers are active.
 *
 * @see RadixTree
 * @see NetworkSpan
 */
template<uint8_t Nu, typename T, uint8_t S = 4, bool useRCU = false>
class LPCTrie
{
    static_assert(Nu > 0,            "N must be >= 1");
    static_assert(S >= 1 && S <= 8, "stride S must be 1..8");

public:
    static constexpr uint8_t N = Nu;

    // The canonical address integer type (uint32_t for IPv4, __uint128_t for IPv6).
    using AddrT  = typename utils::SmallestInteger<N * 8>::type;
    using SpanT  = NetworkSpan<AddrT>;

    static constexpr uint16_t W      = static_cast<uint16_t>(N) * 8; ///< Total bits.
    static constexpr uint16_t FANOUT = static_cast<uint16_t>(1u << S); ///< Children per node.
    static constexpr AddrT    SMASK  = static_cast<AddrT>(FANOUT - 1u); ///< Stride mask.

    /// Inline sparse-mode capacity: how many (index, child) pairs a node holds.
    static constexpr uint8_t SPARSE_CAP = 6;


    /**
     * @brief One prefix entry stored on a node.
     * Sorted by length then lexicographically so the last entry is always
     * the longest-prefix match (exploited by localBest()).
     */
    struct PrefixEntry
    {
        AddrT   addr;   ///< Host-order prefix, host bits zeroed.
        T*      ptr;
        uint8_t len;    ///< Prefix length in bits [0..W].

        bool operator<(const PrefixEntry& o) const noexcept
        {
            return len != o.len ? len < o.len : addr < o.addr;
        }
    };

    struct Node;

    /**
     * Dense child array: FANOUT atomic Node* pointers. Only allocated once a
     * node is promoted past SPARSE_CAP live children.
     * For S≤4 (≤16 children) this is 128 bytes — fits in two cache lines.
     * For S=8 (256 children) this is 2 KB — still faster than sparse search
     * once fanout is genuinely wide, but far too large to pay unconditionally
     * for the common single-child/few-child node.
     */
    struct ChildArray
    {
        std::atomic<Node*> slots[FANOUT]{};
        ChildArray() noexcept = default;
        ChildArray(const ChildArray&) = delete;
        ChildArray& operator=(const ChildArray&) = delete;
    };

    /**
     * @brief A trie node.
     *
     * The lookup hot path only touches skipPattern/skipMask/skipLen, best,
     * and the child storage. Prefixes live inline up to PREFIX_INLINE
     * entries and overflow to a sorted heap array beyond that.
     */
    struct Node
    {
        AddrT   skipPattern{0}; ///< Compressed bits, host-order, right-aligned.
        AddrT   skipMask   {0}; ///< 1-bits for every compressed bit position.
        uint8_t skipLen    {0}; ///< How many bits are compressed.

        std::atomic<uint8_t> sparseCount{0}; ///< Live sparse slots in use (0 while dense).
        std::atomic<T*> best{nullptr}; ///< Cached longest-prefix value for this subtree.
        std::atomic<ChildArray*> denseChildren{nullptr}; ///< List of dense children for this tree.

        /// Sparse children storage
        std::atomic<uint8_t> sparseIdx[SPARSE_CAP]{};   ///< [0,sparseCount) is live index data.
        std::atomic<Node*>   sparseChild[SPARSE_CAP]{}; ///< Parallel to sparseIdx.

        static constexpr uint8_t PREFIX_INLINE = 8;
        uint8_t       nPrefixes{0};
        PrefixEntry*  heapPfx{nullptr};   ///< non-null iff nPrefixes > PREFIX_INLINE
        PrefixEntry   inlinePfx[PREFIX_INLINE];

        uint8_t depth{0};

        Node() noexcept = default;
        Node(const Node&)            = delete;
        Node& operator=(const Node&) = delete;

        ~Node()
        {
            delete[] heapPfx;
            delete denseChildren.load(std::memory_order_relaxed);
        }

        PrefixEntry* prefixBegin() noexcept
            { return heapPfx ? heapPfx : inlinePfx; }
        const PrefixEntry* prefixBegin() const noexcept
            { return heapPfx ? heapPfx : inlinePfx; }
        PrefixEntry* prefixEnd()       noexcept { return prefixBegin() + nPrefixes; }
        const PrefixEntry* prefixEnd() const noexcept { return prefixBegin() + nPrefixes; }

        /** @brief O(n) scan — used only on write path. */
        PrefixEntry* findPrefix(AddrT addr, uint8_t len) noexcept
        {
            for (auto* p = prefixBegin(); p != prefixEnd(); ++p)
                if (p->len == len && p->addr == addr) return p;
            return nullptr;
        }
        const PrefixEntry* findPrefix(AddrT addr, uint8_t len) const noexcept
        {
            for (const auto* p = prefixBegin(); p != prefixEnd(); ++p)
                if (p->len == len && p->addr == addr) return p;
            return nullptr;
        }

        /**
         * @brief Insert or update. Keeps the list sorted.
         * Promotes to heap storage when inline capacity is exhausted.
         */
        void insertPrefix(AddrT addr, uint8_t len, T* ptr)
        {
            if (PrefixEntry* ex = findPrefix(addr, len))
                { ex->ptr = ptr; return; }

            PrefixEntry entry{addr, ptr, len};

            if (nPrefixes < PREFIX_INLINE && !heapPfx)
            {
                inlinePfx[nPrefixes++] = entry;
                std::sort(prefixBegin(), prefixEnd());
                return;
            }

            // Promote or grow heap array.
            uint8_t newCount = nPrefixes + 1;
            PrefixEntry* arr = new PrefixEntry[newCount];
            std::memcpy(arr, prefixBegin(), nPrefixes * sizeof(PrefixEntry));
            arr[nPrefixes] = entry;
            std::sort(arr, arr + newCount);
            delete[] heapPfx;
            heapPfx   = arr;
            nPrefixes = newCount;
        }

        /**
         * @brief Remove an exact match. Returns true if found.
         * Does NOT demote heap→inline after removal (keeps allocator churn low).
         */
        bool removePrefix(AddrT addr, uint8_t len) noexcept
        {
            PrefixEntry* b = prefixBegin();
            PrefixEntry* e = prefixEnd();
            for (PrefixEntry* p = b; p != e; ++p)
            {
                if (p->len == len && p->addr == addr)
                {
                    std::memmove(p, p + 1, static_cast<size_t>(e - p - 1) * sizeof(PrefixEntry));
                    --nPrefixes;
                    return true;
                }
            }
            return false;
        }

        /**
         * @brief The longest prefix stored directly on this node, or nullptr.
         * Because the list is sorted by length ascending, the last entry wins.
         */
        T* localBest() const noexcept
        {
            if (!nPrefixes) return nullptr;
            return prefixEnd()[-1].ptr;
        }

        /** @brief Recompute best by scanning the subtree breadth-first. */
        T* subtreeBest() const noexcept
        {
            // For the purposes of updateBest we just use localBest — the
            // invariant is maintained bottom-up during insert/erase.
            return localBest();
        }

        /**
         * @brief Scan of the sparse index array for @p idx.
         *
         * Bounded by `sparseCount`, not `SPARSE_CAP`: measured live child
         * count is ~1 on a realistic FIB, so this is a 0-or-1-iteration
         * scalar scan in practice. A SIMD version measured slower — its
         * fixed compare/movemask cost loses to an early-exit scalar loop.
         *
         * @return Slot index in [0, SPARSE_CAP) if found, or SPARSE_CAP if
         *         @p idx is not present.
         */
        __attribute__((always_inline))
        uint8_t findSparseSlot(uint8_t idx) const noexcept
        {
            // Acquire pairs with setChild's release-store of sparseCount.
            uint8_t count = sparseCount.load(std::memory_order_acquire);
            for (uint8_t i = 0; i < count; ++i)
                if (sparseIdx[i].load(std::memory_order_relaxed) == idx) return i;
            return SPARSE_CAP;
        }

        /** @brief Acquire-load of child at stride index idx. */
        __attribute__((always_inline))
        Node* getChild(uint8_t idx) const noexcept
        {
            if (ChildArray* dense = denseChildren.load(std::memory_order_acquire))
                return dense->slots[idx].load(std::memory_order_acquire);

            uint8_t slot = findSparseSlot(idx);
            if (slot == SPARSE_CAP) return nullptr;
            return sparseChild[slot].load(std::memory_order_acquire);
        }

        /**
         * @brief Release-store of child at stride index idx.
         *
         * Promotes sparse -> dense once a new distinct index would exceed
         * SPARSE_CAP live slots. Promotion copies the sparse entries into a
         * fresh dense array, then publishes it with a release store so a
         * concurrent reader sees either the complete old sparse state or
         * the complete new dense one, never a mix.
         */
        void setChild(uint8_t idx, Node* child) noexcept
        {
            if (ChildArray* dense = denseChildren.load(std::memory_order_relaxed))
            {
                dense->slots[idx].store(child, std::memory_order_release);
                return;
            }

            uint8_t slot = findSparseSlot(idx);
            if (slot != SPARSE_CAP)
            {
                // Existing index: update in place, no promotion needed.
                sparseChild[slot].store(child, std::memory_order_release);
                return;
            }

            uint8_t count = sparseCount.load(std::memory_order_relaxed);
            if (count < SPARSE_CAP)
            {
                sparseChild[count].store(child, std::memory_order_relaxed);
                sparseIdx[count].store(idx, std::memory_order_relaxed);
                sparseCount.store(static_cast<uint8_t>(count + 1), std::memory_order_release);
                return;
            }

            // Sparse capacity exhausted: promote to dense.
            ChildArray* fresh = new ChildArray();
            for (uint8_t i = 0; i < SPARSE_CAP; ++i)
                fresh->slots[sparseIdx[i].load(std::memory_order_relaxed)].store(
                    sparseChild[i].load(std::memory_order_relaxed),
                    std::memory_order_relaxed);
            fresh->slots[idx].store(child, std::memory_order_relaxed);

            sparseCount.store(0, std::memory_order_relaxed);
            for (auto& s : sparseIdx)
                s.store(0, std::memory_order_relaxed);

            denseChildren.store(fresh, std::memory_order_release);
        }

        /**
         * @brief Atomically exchange child at idx with nullptr.
         * Returns the old pointer.
         */
        Node* removeChild(uint8_t idx) noexcept
        {
            if (ChildArray* dense = denseChildren.load(std::memory_order_relaxed))
                return dense->slots[idx].exchange(nullptr, std::memory_order_acq_rel);

            uint8_t slot = findSparseSlot(idx);
            if (slot == SPARSE_CAP) return nullptr;
            Node* old = sparseChild[slot].exchange(nullptr, std::memory_order_acq_rel);
            uint8_t newCount = static_cast<uint8_t>(sparseCount.load(std::memory_order_relaxed) - 1);
            if (slot != newCount)
            {
                sparseIdx[slot].store(sparseIdx[newCount].load(std::memory_order_relaxed), std::memory_order_relaxed);
                sparseChild[slot].store(
                    sparseChild[newCount].load(std::memory_order_relaxed),
                    std::memory_order_relaxed);
            }
            sparseCount.store(newCount, std::memory_order_release);
            return old;
        }

        bool hasChildren() const noexcept
        {
            if (ChildArray* dense = denseChildren.load(std::memory_order_relaxed))
            {
                for (uint16_t i = 0; i < FANOUT; ++i)
                    if (dense->slots[i].load(std::memory_order_relaxed))
                        return true;
                return false;
            }
            return sparseCount.load(std::memory_order_relaxed) != 0;
        }

        bool isEmpty() const noexcept
        {
            if (nPrefixes) return false;
            return !hasChildren();
        }

        /**
         * @brief Invoke @p fn(idx, child) for every live child, dense or sparse.
         * Used only by write-path/teardown traversals (forEachNode,
         * destroyAll, retireNode) — never by the lookup hot path.
         */
        template<typename F>
        void forEachChild(F&& fn) const noexcept
        {
            if (ChildArray* dense = denseChildren.load(std::memory_order_relaxed))
            {
                for (uint16_t i = 0; i < FANOUT; ++i)
                    if (Node* c = dense->slots[i].load(std::memory_order_relaxed))
                        fn(static_cast<uint8_t>(i), c);
                return;
            }
            uint8_t count = sparseCount.load(std::memory_order_relaxed);
            for (uint8_t i = 0; i < count; ++i)
                if (Node* c = sparseChild[i].load(std::memory_order_relaxed))
                    fn(sparseIdx[i].load(std::memory_order_relaxed), c);
        }
    };

    // PUBLIC INTERFACE

    LPCTrie()  noexcept = default;
    ~LPCTrie() noexcept { clear(); }

    LPCTrie(const LPCTrie&)            = delete;
    LPCTrie& operator=(const LPCTrie&) = delete;

    /**
     * @brief Longest-prefix lookup — the hot path.
     *
     * At each node: validate skip bits, read the cached best-match, then
     * extract the next S-bit stride and descend. O(W/S) iterations, zero
     * byte-array operations.
     *
     * @param addr  Host-order address (from NetworkSpan implicit conversion).
     * @return      Longest matching prefix value, or nullptr.
     */
    __attribute__((hot))
    T* lookup(const SpanT& span) const noexcept
    {
        const AddrT addr = static_cast<AddrT>(span);

        const Node* n    = root_.load(std::memory_order_acquire);
        T*          best = nullptr;
        uint16_t    pos  = 0;

        while (n) [[likely]]
        {
            if (n->skipLen)
            {
                if (((addr ^ n->skipPattern) & n->skipMask) != 0) [[unlikely]]
                    break;
                pos += n->skipLen;
            }

            if (T* v = n->best.load(std::memory_order_relaxed))
                best = v;

            if (pos >= W) [[unlikely]]
                break;

            const uint16_t shift = static_cast<uint16_t>(W - pos - S);
            const uint8_t  idx   = static_cast<uint8_t>((addr >> shift) & SMASK);
            pos += S;

            n = n->getChild(idx);
        }

        return best;
    }

    /**
     * @brief Exact-match lookup: returns a value only when both the prefix
     *        bytes and the prefix length match precisely.
     *
     * Unlike @c lookup, this does not return a covering prefix — the key must
     * match @p pfx/@p len exactly or the result is nullptr.
     *
     * @param pfx Network-order prefix bytes (must be @c N bytes).
     * @param len Prefix length in bits [0..W].
     * @return Exact match pointer, or nullptr if not found.
     */
    T* lookupExact(const uint8_t* pfx, uint8_t len) const noexcept
    {
        if (len > W) return nullptr;
        const AddrT masked = applyMask(toHostOrder(pfx), len);

        const Node* n   = root_.load(std::memory_order_acquire);
        uint16_t    pos = 0;

        while (n)
        {
            if (n->skipLen)
            {
                if (((masked ^ n->skipPattern) & n->skipMask) != 0)
                    return nullptr;
                pos += n->skipLen;
            }

            if (const PrefixEntry* e = n->findPrefix(masked, len))
                return e->ptr;

            if (pos >= W) break;

            const uint16_t shift = static_cast<uint16_t>(W - pos - S);
            const uint8_t  idx   = static_cast<uint8_t>((masked >> shift) & SMASK);
            pos += S;
            n = n->getChild(idx);
        }
        return nullptr;
    }

    /**
     * @brief Inserts or updates a prefix entry.
     *
     * If a matching prefix already exists its pointer is updated in-place.
     * Otherwise a new `PrefixEntry` is added and the `best` cache on the
     * covering node and all ancestors is updated with release semantics.
     *
     * @param pfx   Network-order prefix bytes (must be @c N bytes).
     * @param len   Prefix length in bits [0..W].
     * @param entry Caller-owned value pointer; the trie stores it but does not
     *              take ownership.
     * @return True on success; false if @p len > W.
     */
    bool insert(const uint8_t* pfx, uint8_t len, T* entry)
    {
        if (len > W) return false;
        const AddrT masked = applyMask(toHostOrder(pfx), len);

        // Ensure root exists.
        if (!root_.load(std::memory_order_acquire))
        {
            Node* fresh    = new Node();
            Node* expected = nullptr;
            if (!root_.compare_exchange_strong(expected, fresh,
                    std::memory_order_release, std::memory_order_relaxed))
                delete fresh;
        }

        insertAt(root_.load(std::memory_order_relaxed), masked, len, entry, 0);
        return true;
    }

    /**
     * @brief Removes a prefix entry.
     *
     * Unlinks the entry from its node's prefix list and prunes any nodes that
     * become empty as a result. Updates the `best` cache on affected ancestors.
     * If @c useRCU is true, pruned nodes are retired via @ref utils::RCU::retire.
     *
     * @param pfx Network-order prefix bytes (must be @c N bytes).
     * @param len Prefix length in bits [0..W].
     * @return True if the prefix was found and removed; false if not present.
     */
    bool erase(const uint8_t* pfx, uint8_t len)
    {
        if (len > W) return false;
        const AddrT masked = applyMask(toHostOrder(pfx), len);

        Node* r = root_.load(std::memory_order_acquire);
        if (!r) return false;
        return eraseAt(r, nullptr, 0, masked, len, 0);
    }

    /**
     * @brief Destroys all trie nodes and resets to an empty state.
     *
     * Performs a post-order traversal, deleting every node. Does not touch the
     * objects pointed to by stored `T*` entries — caller retains ownership.
     *
     * @warning Not safe to call while any reader holds an RCU guard or is
     *          mid-lookup. Coordinate externally before calling.
     */
    void clear() noexcept
    {
        Node* old = root_.exchange(nullptr, std::memory_order_acq_rel);
        destroyAll(old);
    }

    /**
     * @brief Visits every prefix entry in unspecified traversal order.
     *
     * @tparam F Callable with signature `void(AddrT host_order_addr, uint8_t len, T* ptr)`.
     * @param fn Visitor invoked once per prefix entry.
     */
    template<typename F>
    void forEach(F&& fn) const noexcept
    {
        const Node* r = root_.load(std::memory_order_acquire);
        if (r) forEachNode(r, std::forward<F>(fn));
    }

    // ── Static helpers (public for testing) ──────────────────────────────────

    /**
     * @brief Convert N network-order bytes to a host-order AddrT integer.
     *
     * "Host order" here always means big-endian integer order, not the
     * platform's native endianness: bit 0 of the address sits in the
     * highest bit of the returned integer.
     */
    static AddrT toHostOrder(const uint8_t* net) noexcept
    {
        // byte[0] lands in bits [W-1..W-8], byte[1] in [W-9..W-16], etc.
        AddrT v = 0;
        for (uint8_t i = 0; i < N; ++i)
            v = (v << 8) | static_cast<AddrT>(net[i]);
        return v;
    }

    /**
     * @brief Zero host bits beyond len. Works for any unsigned integer width.
     */
    static AddrT applyMask(AddrT addr, uint8_t len) noexcept
    {
        if (len == 0)  return AddrT{0};
        if (len >= W)  return addr;
        // Shift a full-width mask right by (W - len) positions.
        // Special-case: shifting by W bits is UB for fixed-width types.
        AddrT mask = ~AddrT{0};
        mask <<= (W - len);
        return addr & mask;
    }

private:

    /**
     * @brief Build skipMask: a mask with exactly `len` high bits set,
     * aligned to bit position `pos` within the W-bit address.
     * Example: W=32, pos=8, len=8 → 0x00FF0000
     */
    static AddrT makeMask(uint16_t pos, uint8_t len) noexcept
    {
        constexpr AddrT ALL_ONES = ~AddrT{0};
        if (len == 0) return AddrT{0};
        if (len >= W) return ALL_ONES;
        // len consecutive 1s in the low bits, shifted left to position pos.
        const AddrT low_mask = (AddrT{1} << len) - AddrT{1};
        return low_mask << (W - pos - len);
    }

    /**
     * @brief Count how many bits of `a` and `b` agree, starting at `pos`,
     * for up to `maxBits` bits. Returns the count.
     */
    static uint8_t commonSkipLen(AddrT a, AddrT b,
                                  uint16_t pos, uint16_t maxBits) noexcept
    {
        uint8_t count = 0;
        for (uint16_t i = 0; i < maxBits; ++i)
        {
            const uint16_t bitPos = pos + i;
            const uint16_t shift  = static_cast<uint16_t>(W - bitPos - 1);
            if (((a >> shift) & 1) != ((b >> shift) & 1)) break;
            ++count;
        }
        return count;
    }

    /**
     * @brief Push `entry` into `n->best` if it is non-null.
     */
    static void updateBest(Node* n, T* entry) noexcept
    {
        if (entry)
            n->best.store(entry, std::memory_order_release);
    }

    /**
     * @brief Recompute `n->best` from the node's own prefix list.
     * Does NOT recurse into children — callers chain bottom-up.
     */
    static void recomputeBest(Node* n) noexcept
    {
        n->best.store(n->localBest(), std::memory_order_release);
    }

    /**
     * @brief Recursive insertion into the subtree at `n`, having consumed `pos` bits.
     *
     * Invariant: on entry, the `pos` bits [0..pos) of `pfx` have been
     * validated or consumed by parent nodes and this node's skip.
     */
    void insertAt(Node* n, AddrT pfx, uint8_t len, T* entry, uint16_t pos)
    {
        // 1. Consume skip bits (Path Compression)
        if (n->skipLen > 0)
        {
            const uint8_t match = commonSkipLen(pfx, n->skipPattern, pos, n->skipLen);
            if (match < n->skipLen)
            {
                splitNode(n, pfx, len, entry, pos, match);
                return;
            }
            pos += n->skipLen;
        }

        // 2. Prefix terminates on this node.
        if (pos >= len || (len - pos) <= S)
        {
            n->insertPrefix(pfx, len, entry);
            // Update this node's best match to its own longest internal prefix.
            n->best.store(n->localBest(), std::memory_order_release);
            return;
        }

        // 3. Descend.
        const uint16_t shift = static_cast<uint16_t>(W - pos - S);
        const uint8_t  idx   = static_cast<uint8_t>((pfx >> shift) & SMASK);
        pos += S;

        Node* child = n->getChild(idx);
        if (!child)
        {
            // Create a new leaf
            Node* leaf   = new Node();
            leaf->depth  = static_cast<uint8_t>(pos / S);

            const uint16_t remaining = static_cast<uint16_t>(len - pos);
            if (remaining > 0)
            {
                leaf->skipLen     = static_cast<uint8_t>(remaining > 255 ? 255 : remaining);
                leaf->skipPattern = pfx;
                leaf->skipMask    = makeMask(pos, leaf->skipLen);
            }

            // INHERITANCE: The child must inherit the parent's current best
            // as a fallback for LPM.
            T* parentBest = n->best.load(std::memory_order_relaxed);
            if (parentBest) leaf->best.store(parentBest, std::memory_order_relaxed);

            leaf->insertPrefix(pfx, len, entry);

            // Now update the child's best with its own new prefix.
            updateBest(leaf, entry);

            n->setChild(idx, leaf);

            return;
        }

        // INHERITANCE: Before descending, ensure the child knows about the
        // parent's best match if the child doesn't have a better one.
        T* parentBest = n->best.load(std::memory_order_relaxed);
        if (parentBest) updateBest(child, parentBest);

        insertAt(child, pfx, len, entry, pos);
    }

    void splitNode(Node* n, AddrT pfx, uint8_t len, T* entry,
                   uint16_t pos, uint8_t matchLen)
    {
        const uint8_t  oldSkipLen = n->skipLen;
        const AddrT    oldPattern = n->skipPattern;

        // Create a new sub-node that will hold n's original data
        Node* sub      = new Node();

        // Move prefixes from n to sub
        if (n->nPrefixes) {
            for (auto* p = n->prefixBegin(); p != n->prefixEnd(); ++p)
                sub->insertPrefix(p->addr, p->len, p->ptr);

            delete[] n->heapPfx;
            n->heapPfx = nullptr;
            n->nPrefixes = 0;
        }

        // Move children from n to sub, inheriting whichever mode n is in.
        if (ChildArray* dense = n->denseChildren.load(std::memory_order_relaxed))
        {
            sub->denseChildren.store(dense, std::memory_order_relaxed);
            n->denseChildren.store(nullptr, std::memory_order_relaxed);
        }
        else if (uint8_t nCount = n->sparseCount.load(std::memory_order_relaxed))
        {
            for (uint8_t i = 0; i < nCount; ++i)
            {
                sub->sparseIdx[i].store(n->sparseIdx[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
                sub->sparseChild[i].store(n->sparseChild[i].load(std::memory_order_relaxed),
                                           std::memory_order_relaxed);
            }
            // sub isn't published until n->setChild() below, so release
            // here just needs to precede that, not guard readers directly.
            sub->sparseCount.store(nCount, std::memory_order_release);
            n->sparseCount.store(0, std::memory_order_relaxed);
            for (auto& s : n->sparseIdx)
                s.store(0, std::memory_order_relaxed);
        }

        // Setup sub-node skip bits (the remaining skip bits after the split)
        const uint16_t branchPos = pos + matchLen;
        const uint16_t subPos    = branchPos + S;

        if (oldSkipLen > matchLen + S) {
            sub->skipLen = oldSkipLen - (matchLen + S);
            sub->skipPattern = oldPattern;
            sub->skipMask = makeMask(subPos, sub->skipLen);
        }

        // Recompute sub's best now that it has its prefixes back
        sub->best.store(sub->localBest(), std::memory_order_relaxed);

        // Update original node n to only cover the matched skip prefix
        n->skipLen = matchLen;
        n->skipMask = makeMask(pos, matchLen);
        n->best.store(nullptr, std::memory_order_release); // Will be re-evaluated

        // Link sub as a child of n at the diverging bit
        const uint16_t shift = static_cast<uint16_t>(W - branchPos - S);
        const uint8_t oldIdx = static_cast<uint8_t>((oldPattern >> shift) & SMASK);
        n->setChild(oldIdx, sub);

        // Insert the new entry into the newly restructured tree
        insertAt(n, pfx, len, entry, pos);
    }

    /**
     * @brief Recursive erasure. Returns true on success.
     * Updates `best` bottom-up after removal.
     * Prunes childless, prefix-free nodes.
     */
    bool eraseAt(Node* n, Node* parent, uint8_t parentIdx,
                 AddrT pfx, uint8_t len, uint16_t pos)
    {
        if (n->skipLen)
        {
            if (((pfx ^ n->skipPattern) & n->skipMask) != 0)
                return false;
            pos += n->skipLen;
        }

        if (n->removePrefix(pfx, len))
        {
            recomputeBest(n);
            if (n->isEmpty() && parent)
            {
                parent->removeChild(parentIdx);
                retireNode(n);
            }
            return true;
        }

        if (pos >= W) return false;

        const uint16_t shift = static_cast<uint16_t>(W - pos - S);
        const uint8_t  idx   = static_cast<uint8_t>((pfx >> shift) & SMASK);
        pos += S;

        Node* child = n->getChild(idx);
        if (!child) return false;

        const bool removed = eraseAt(child, n, idx, pfx, len, pos);
        if (removed)
            recomputeBest(n);  // child may have been pruned or changed
        return removed;
    }

    template<typename F>
    static void forEachNode(const Node* n, F&& fn) noexcept
    {
        for (const PrefixEntry* p = n->prefixBegin(); p != n->prefixEnd(); ++p)
            fn(p->addr, p->len, p->ptr);

        n->forEachChild([&](uint8_t, const Node* child) { forEachNode(child, fn); });
    }


    /** Post-order recursive deletion.  NOT deferred through RCU — this is
     *  @brief only called from `clear()` after all writers have finished. */
    static void destroyAll(Node* n) noexcept
    {
        if (!n) return;
        n->forEachChild([](uint8_t, Node* child) { destroyAll(child); });
        delete n;
    }

    /**
     * @brief Retire a single node: immediately if !useRCU, deferred otherwise.
     * Used during incremental erase, not during clear().
     */
    static void retireNode(Node* n) noexcept
    {
        if (!n) return;
        // Recursively retire children too before the node itself,
        // so readers that still hold a pointer to n see valid children.
        if constexpr (useRCU)
        {
            // Schedule child retirements first.
            n->forEachChild([](uint8_t, Node* c) { retireNode(c); });
            auto deleter = [](void* ctx) noexcept {
                destroyAll(static_cast<Node*>(ctx));
            };
            utils::RCU::retire(deleter, n);
        }
        else
        {
            destroyAll(n);
        }
    }

    std::atomic<Node*> root_{nullptr};
};

} // namespace types

#endif // LPC_TRIE_HPP
