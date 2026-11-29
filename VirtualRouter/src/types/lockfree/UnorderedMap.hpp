/**
 * @file UnorderedMap.hpp
 * @brief Single-writer, wait-free-reader hash map of any value type (open addressing, RCU reclamation).
 * @ingroup TYPES
 */

#ifndef TYPES_LOCKFREE_UNORDERED_MAP_HPP
#define TYPES_LOCKFREE_UNORDERED_MAP_HPP

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <new>
#include <optional>
#include <type_traits>
#include <utility>
#include <RCU.hpp>

namespace types::lockfree
{

namespace detail
{

/// @brief @p V can live inline as a lock-free `std::atomic<V>`; the atomic is only named once @p V is trivially copyable.
template<typename V>
concept InlineAtomic = std::is_trivially_copyable_v<V> && std::atomic<V>::is_always_lock_free;

} // namespace detail

/**
 * @brief Unordered map with one writer thread and any number of wait-free readers; any mapped type, reclaimed through RCU.
 * @ingroup TYPES
 *
 * ## Value storage
 * A trivially copyable @p Value whose `std::atomic<Value>` is always lock-free is held as that atomic
 * (`Entry::value` is a `std::atomic<Value>`). Any other @p Value is constructed directly inside its entry (no `Value*`)
 * and mutated in place through @ref visit; such a type holds atomic members for whatever readers read, which also makes
 * it non-copyable and non-movable: build it in place with @ref emplace and reach it with @ref visit.
 * @ref insert, @ref insertOrAssign, @ref find, @ref get and @ref compareExchange are for atomic-capable types only.
 * An entry never moves for as long as it is in the map, so a pointer to it (or to its value) stays valid until it is
 * erased and the readers' guards have ended.
 *
 * Reads (find, get, contains, visit, findAtomic, iteration) are wait-free from any thread. Writes (insert, emplace,
 * insertOrAssign, erase, clear) must all come from ONE thread at a time. For atomic values, updates through
 * @ref compareExchange or a visited atomic are safe from any thread, since they touch only the value.
 *
 * ## Structure
 * One open-addressed, linearly probed table of cells, each a 64-bit hash tag plus a pointer to an entry that holds the
 * key and the value. A lookup compares the tag and only then follows the pointer to confirm the key, so any key type
 * works. A tag of zero marks a never-used cell and ends a probe; an erased cell keeps its tag and loses its pointer (a
 * tombstone), so a probe passes it, and a later insert reuses it. Growth, and compaction once tombstones pile up,
 * builds a whole new table of the same entries and swaps one pointer; the old table is retired through RCU.
 *
 * ## Publication
 * The writer fills an entry, stores its pointer into the cell with release, then stores the tag with release; a reader
 * that acquires the tag sees the pointer and a complete entry. Erase is one exchange of the pointer to null.
 *
 * ## Memory (RCU)
 * RCU is used only to reclaim memory, and the map takes no guards itself: every read (find, get, contains, visit,
 * findAtomic, iteration) must run under the caller's `utils::RCU::Guard`. An erased entry, the value inside it, and a
 * replaced table are handed to `utils::RCU::retire`, so a guarded reader never sees them freed. Once the grace period
 * ends an entry is destroyed and its storage returns to the map's entry pool. A reader that loaded the table before a
 * swap keeps probing the old table, so it may miss entries inserted since.
 *
 * ## Lifetime
 * The destructor frees everything directly with no RCU; no thread may be using the map at that point.
 *
 * @warning Never call erase/clear/insert/emplace/insertOrAssign while holding a `utils::RCU::Guard`: they retire memory
 *          (an insert does when the table grows), and `utils::RCU::retire` can run `synchronize()`, which deadlocks
 *          against another thread doing the same under its guard. A growth also waits out the readers' guards, so the
 *          writer stalls for as long as the longest guard, plus an O(n) copy of the cells.
 * @warning Do not insert while an @ref iterator is in use: a growth swaps the table the iterator is walking.
 *
 * @tparam Key            Key type; copy-constructible, hashable by @p Hash, comparable by @p KeyEqual.
 * @tparam Value          Mapped type; any type, constructed in place (never copied or moved) unless it is atomic-capable.
 * @tparam Hash           Hash functor, `size_t(const Key&)`; its result is mixed, so a weak hash such as `std::hash<int>` is fine.
 * @tparam KeyEqual       Equality functor, `bool(const Key&, const Key&)`.
 * @tparam MaxLoadPercent Percentage of cells (live entries plus tombstones) at which the table is rebuilt.
 */
template<
    typename Key,
    typename Value,
    typename Hash     = std::hash<Key>,
    typename KeyEqual = std::equal_to<Key>,
    size_t   MaxLoadPercent = 70
>
class UnorderedMap
{
    static_assert(MaxLoadPercent >= 10 && MaxLoadPercent <= 90, "MaxLoadPercent must leave empty cells for probes to end on");

public:
    /// @brief True when values are held as a lock-free `std::atomic<Value>`; false when the object itself sits in the entry.
    static constexpr bool kInlineValue = detail::InlineAtomic<Value>;

    /// @brief The type of `Entry::value`: `std::atomic<Value>` for atomic-capable types, `Value` itself otherwise.
    using Slot = std::conditional_t<kInlineValue, std::atomic<Value>, Value>;

    /// @brief One entry as iteration hands it out; the value is the live slot, not a copy.
    struct Entry
    {
        const Key key;
        Slot value;

        template<typename... Args>
        explicit Entry(const Key& k, Args&&... args) : key(k), value(std::forward<Args>(args)...) {}
    };

private:
    // A cell: the entry's hash tag (0 = never used) and its pointer (null = erased).
    struct Cell
    {
        std::atomic<uint64_t> tag{0};
        std::atomic<Entry*> entry{nullptr};
    };

    // Header of one table; the cells follow it in the same allocation.
    struct alignas(64) Table
    {
        size_t mask;

        explicit Table(size_t capacity) noexcept : mask(capacity - 1) {}

        Cell* cells() noexcept { return reinterpret_cast<Cell*>(this + 1); }
        const Cell* cells() const noexcept { return reinterpret_cast<const Cell*>(this + 1); }
        size_t capacity() const noexcept { return mask + 1; }

        static Table* make(size_t capacity)
        {
            void* mem = ::operator new(sizeof(Table) + capacity * sizeof(Cell), std::align_val_t{alignof(Table)});
            Table* t  = ::new (mem) Table(capacity);
            ::new (static_cast<void*>(t->cells())) Cell[capacity]();
            return t;
        }

        static void destroy(void* t) noexcept
        {
            ::operator delete(t, std::align_val_t{alignof(Table)});
        }
    };

    // Per-map entry pool. Entries are carved from kChunkBytes-aligned chunks and recycled through a free list once their
    // RCU grace period ends. A chunk header names its pool, so a retired entry finds the pool from its own address; the
    // pool is reference-counted (the map, plus one per entry still awaiting reclamation) so it outlives the map when it must.
    class Pool
    {
        struct Chunk { Pool* owner; Chunk* next; };
        struct FreeBlock { FreeBlock* next; };

    public:
        static constexpr size_t kChunkBytes = 64 * 1024;
        static constexpr size_t kAlign  = alignof(Entry) > alignof(Chunk) ? alignof(Entry) : alignof(Chunk);
        static constexpr size_t kHeader = (sizeof(Chunk) + kAlign - 1) / kAlign * kAlign;
        static constexpr size_t kBlock  = sizeof(Entry) > sizeof(FreeBlock) ? sizeof(Entry) : sizeof(FreeBlock);
        static constexpr size_t kStride = (kBlock + kAlign - 1) / kAlign * kAlign;
        static_assert(kHeader + kStride <= kChunkBytes, "Entry too large for the entry pool");

        Pool() = default;
        Pool(const Pool&) = delete;
        Pool& operator=(const Pool&) = delete;

        ~Pool()
        {
            for (Chunk* c = chunks; c;)
            {
                Chunk* nx = c->next;
                ::operator delete(static_cast<void*>(c), std::align_val_t{kChunkBytes});
                c = nx;
            }
        }

        /// @brief The pool that owns @p entry, read from its chunk header.
        static Pool* ownerOf(const void* entry) noexcept
        {
            return reinterpret_cast<const Chunk*>(reinterpret_cast<uintptr_t>(entry) & ~(uintptr_t{kChunkBytes} - 1))->owner;
        }

        /// @brief Raw storage for one Entry. Writer thread only.
        void* allocate()
        {
            if (!local)
                local = remote.exchange(nullptr, std::memory_order_acquire);
            if (local)
            {
                FreeBlock* b = local;
                local = b->next;
                return b;
            }
            if (room < kStride)
                newChunk();
            void* p = bump;
            bump += kStride;
            room -= kStride;
            return p;
        }

        /// @brief Returns storage whose object is already destroyed. Any thread.
        void release(void* p) noexcept
        {
            auto* b = ::new (p) FreeBlock;
            b->next = remote.load(std::memory_order_relaxed);
            while (!remote.compare_exchange_weak(b->next, b, std::memory_order_release, std::memory_order_relaxed)) {}
        }

        void ref() noexcept { refs.fetch_add(1, std::memory_order_relaxed); }

        void unref() noexcept
        {
            if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
                delete this;
        }

    private:
        void newChunk()
        {
            auto* mem = static_cast<std::byte*>(::operator new(kChunkBytes, std::align_val_t{kChunkBytes}));
            chunks = ::new (static_cast<void*>(mem)) Chunk{this, chunks};
            bump   = mem + kHeader;
            room   = kChunkBytes - kHeader;
        }

        std::atomic<size_t> refs{1};
        std::atomic<FreeBlock*> remote{nullptr};    ///< Blocks freed by reclaimers; the writer takes the whole list at once.
        FreeBlock* local = nullptr;                 ///< Writer-private free list.
        Chunk* chunks    = nullptr;                 ///< Writer-owned; freed by the last unref.
        std::byte* bump  = nullptr;
        size_t room      = 0;
    };

    static constexpr size_t kMinCapacity = 8;
    static constexpr size_t kMaxCapacity = size_t{1} << 40;

public:
    /**
     * @brief Creates an empty map.
     * @param initialBuckets Starting cell count, rounded up to a power of two (at least 8). The table grows on its own.
     */
    explicit UnorderedMap(size_t initialBuckets = 16)
        : initialCapacity(std::bit_ceil(std::clamp<size_t>(initialBuckets, kMinCapacity, kMaxCapacity))), pool(new Pool)
    {
        table.store(Table::make(initialCapacity), std::memory_order_release);
    }

    ~UnorderedMap()
    {
        Table* t = table.load(std::memory_order_relaxed);
        Cell* cells = t->cells();
        for (size_t i = 0; i < t->capacity(); ++i)
            if (Entry* e = cells[i].entry.load(std::memory_order_relaxed))
                e->~Entry();
        Table::destroy(t);
        pool->unref();
    }

    UnorderedMap(const UnorderedMap&)            = delete;
    UnorderedMap& operator=(const UnorderedMap&) = delete;
    UnorderedMap(UnorderedMap&&)                 = delete;
    UnorderedMap& operator=(UnorderedMap&&)      = delete;

    /**
     * @brief Inserts @p key with @p value if the key is absent; an existing value is left untouched. Writer thread only.
     * @param key   Key to insert.
     * @param value Initial value for a newly inserted key.
     * @return True if the key was inserted; false if it was already present.
     */
    bool insert(const Key& key, Value value)
        requires kInlineValue
    {
        return put<false>(key, value);
    }

    /**
     * @brief Constructs the value for @p key in place from @p args if the key is absent; otherwise @p args are unused.
     *
     * The only way to add a non-atomic value: it is built inside its entry and never copied or moved. Writer thread only.
     *
     * @param key  Key to insert.
     * @param args Constructor arguments for the value.
     * @return True if the key was inserted; false if it was already present.
     */
    template<typename... Args>
    bool emplace(const Key& key, Args&&... args)
    {
        return put<false>(key, std::forward<Args>(args)...);
    }

    /**
     * @brief Inserts @p key with @p value, or atomically stores @p value into the existing entry. Writer thread only.
     * @param key   Key to insert or update.
     * @param value Value to insert or store.
     * @return True if the key was newly inserted; false if an existing value was overwritten.
     */
    bool insertOrAssign(const Key& key, Value value)
        requires kInlineValue
    {
        return put<true>(key, value);
    }

    /**
     * @brief Atomically loads the value mapped to @p key.
     * @param key Key to look up.
     * @param[out] out Receives the value when the key is present; untouched otherwise.
     * @return True if the key was present.
     */
    bool find(const Key& key, Value& out) const noexcept
        requires kInlineValue
    {
        return visit(key, [&](const Slot& s) { out = s.load(std::memory_order_acquire); });
    }

    /**
     * @brief Atomically loads the value mapped to @p key.
     * @param key Key to look up.
     * @return The value, or `std::nullopt` if the key is absent.
     */
    std::optional<Value> get(const Key& key) const noexcept
        requires kInlineValue
    {
        std::optional<Value> result;
        visit(key, [&](const Slot& s) { result.emplace(s.load(std::memory_order_acquire)); });
        return result;
    }

    /**
     * @brief Tests whether @p key is present.
     * @param key Key to look up.
     * @return True if present at the moment of the search.
     */
    bool contains(const Key& key) const noexcept
    {
        return findEntry(key) != nullptr;
    }

    /**
     * @brief Runs @p fn on the value slot of @p key. The caller's RCU guard keeps the entry and its value alive.
     *
     * Atomic types: @p fn gets the `std::atomic<Value>&` for in-place atomic ops (`fetch_add`, `compare_exchange_*`,
     * ...). Other types: @p fn gets the `Value&` itself and may read or mutate it in place. @p fn must not keep the
     * reference after it returns, and must not modify the map.
     *
     * @param key Key to look up.
     * @param fn  Callable taking `Slot&`.
     * @return True if the key was present and @p fn ran.
     */
    template<typename Fn>
    bool visit(const Key& key, Fn&& fn) const
    {
        Entry* e = findEntry(key);
        if (!e)
            return false;
        std::forward<Fn>(fn)(e->value);
        return true;
    }

    /**
     * @brief Returns the value slot of @p key.
     * @param key Key to look up.
     * @return Pointer to the slot, or nullptr if absent.
     */
    Slot* findAtomic(const Key& key) const noexcept
    {
        Entry* e = findEntry(key);
        return e ? &e->value : nullptr;
    }

    /**
     * @brief Atomic compare-and-swap on the value of @p key. Inline (atomic) values only.
     * @param key Key whose value is swapped.
     * @param[in,out] expected Value expected; on failure receives the current value.
     * @param desired Value stored on success.
     * @return True if the key was present and the swap succeeded.
     */
    bool compareExchange(const Key& key, Value& expected, Value desired) noexcept
        requires kInlineValue
    {
        bool swapped = false;
        visit(key, [&](std::atomic<Value>& v) {
            swapped = v.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
        });
        return swapped;
    }

    /**
     * @brief Removes @p key and retires its entry through RCU. Writer thread only; never under an RCU guard.
     * @param key Key to remove.
     * @return True if the key was removed; false if it was absent.
     */
    bool erase(const Key& key)
    {
        const uint64_t tag = tagOf(key);
        Table* t = table.load(std::memory_order_relaxed);
        Cell* cells = t->cells();
        for (size_t i = tag & t->mask;; i = (i + 1) & t->mask)
        {
            const uint64_t ct = cells[i].tag.load(std::memory_order_relaxed);
            if (ct == 0)
                return false;
            Entry* e = cells[i].entry.load(std::memory_order_relaxed);
            if (ct == tag && e && equal(e->key, key))
            {
                unlink(cells[i], e);
                return true;
            }
        }
    }

    /**
     * @brief Iterator over the entries; the caller holds the RCU guard for as long as it is used.
     *
     * Weakly consistent against the writer: an entry inserted or erased during the walk may or may not be seen; each
     * entry is seen at most once. It walks the table that was current when it was created.
     */
    class iterator
    {
    public:
        using value_type        = Entry;
        using difference_type   = std::ptrdiff_t;
        using reference         = Entry&;
        using pointer           = Entry*;
        using iterator_category = std::forward_iterator_tag;

        iterator() noexcept = default;

        Entry& operator*() const noexcept { return *cur; }
        Entry* operator->() const noexcept { return cur; }

        iterator& operator++() noexcept
        {
            ++idx;
            settle();
            return *this;
        }

        iterator operator++(int) noexcept
        {
            iterator prior = *this;
            ++*this;
            return prior;
        }

        bool operator==(const iterator& o) const noexcept { return cur == o.cur; }
        bool operator==(std::default_sentinel_t) const noexcept { return cur == nullptr; }

    private:
        friend class UnorderedMap;

        iterator(const Table* t, size_t i) noexcept : tbl(t), idx(i) { settle(); }

        // Moves to the first live cell at or after idx.
        void settle() noexcept
        {
            cur = nullptr;
            for (; idx <= tbl->mask; ++idx)
            {
                if (Entry* e = tbl->cells()[idx].entry.load(std::memory_order_acquire))
                {
                    cur = e;
                    return;
                }
            }
        }

        const Table* tbl = nullptr;
        size_t idx       = 0;
        Entry* cur       = nullptr;
    };

    /**
     * @brief Erases the entry @p pos points at and returns the iterator to the entry after it. Writer thread only.
     *
     * Use it to delete during a walk: `for (auto it = map.begin(); it != map.end();) it = pred(*it) ? map.erase(it) : ++it;`
     * It erases the cell directly, with no second lookup. @p pos and any copy of it are invalid afterwards. Never call
     * it under an RCU guard, and do not insert during the walk.
     *
     * @param pos Iterator to an entry of this map.
     * @return Iterator to the following entry, or the end marker.
     */
    iterator erase(iterator pos)
    {
        iterator next = pos;
        ++next;
        Table* t = table.load(std::memory_order_relaxed);
        unlink(t->cells()[pos.idx], pos.cur);
        return next;
    }

    /// @brief Iterator at the first entry.
    iterator begin() const noexcept { return iterator(table.load(std::memory_order_acquire), 0); }

    /// @brief End marker.
    std::default_sentinel_t end() const noexcept { return {}; }

    /// @brief Erases every entry. Writer thread only; never under an RCU guard.
    void clear()
    {
        Table* old = table.load(std::memory_order_relaxed);
        table.store(Table::make(initialCapacity), std::memory_order_release);
        used = 0;
        count.store(0, std::memory_order_relaxed);

        Cell* cells = old->cells();
        for (size_t i = 0; i < old->capacity(); ++i)
            if (Entry* e = cells[i].entry.load(std::memory_order_relaxed))
                retireEntry(e);
        retireTable(old);
    }

    /// @brief Entry count; exact on the writer thread, possibly a step behind on a reader.
    size_t size() const noexcept { return count.load(std::memory_order_relaxed); }

    bool empty() const noexcept { return size() == 0; }

    /// @brief Current cell count of the table (power of two).
    size_t buckets() const noexcept { return table.load(std::memory_order_relaxed)->capacity(); }

private:
    static constexpr uint64_t kTagBit = uint64_t{1} << 63;

    static constexpr uint64_t mix(uint64_t x) noexcept
    {
        x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ull;
        x ^= x >> 27; x *= 0x94d049bb133111ebull;
        return x ^ (x >> 31);
    }

    // The cell tag: a mixed hash with its top bit set, so it is never the 0 that marks an unused cell.
    uint64_t tagOf(const Key& key) const noexcept { return mix(static_cast<uint64_t>(hasher(key))) | kTagBit; }

    // Reader search; caller holds a guard.
    Entry* findEntry(const Key& key) const noexcept
    {
        const uint64_t tag = tagOf(key);
        const Table* t     = table.load(std::memory_order_acquire);
        const Cell* cells  = t->cells();
        for (size_t i = tag & t->mask;; i = (i + 1) & t->mask)
        {
            const uint64_t ct = cells[i].tag.load(std::memory_order_acquire);
            if (ct == 0)
                return nullptr;
            if (ct == tag)
            {
                Entry* e = cells[i].entry.load(std::memory_order_acquire);
                if (e && equal(e->key, key))
                    return e;
            }
        }
    }

    // Writer: builds an entry in pool storage; the storage goes back to the pool if construction throws.
    template<typename... Args>
    Entry* makeEntry(const Key& key, Args&&... args)
    {
        void* mem = pool->allocate();
        try
        {
            return ::new (mem) Entry(key, std::forward<Args>(args)...);
        }
        catch (...)
        {
            pool->release(mem);
            throw;
        }
    }

    // Writer: an unlinked entry is destroyed and its storage recycled once no reader can still hold it.
    void retireEntry(Entry* e)
    {
        pool->ref();
        utils::RCU::retire(&reclaimEntry, e);
    }

    static void reclaimEntry(void* p) noexcept
    {
        auto* e     = static_cast<Entry*>(p);
        Pool* owner = Pool::ownerOf(e);
        e->~Entry();
        owner->release(e);
        owner->unref();
    }

    // Writer: tombstones a cell (its tag stays so probes pass it) and retires the entry it held.
    void unlink(Cell& c, Entry* e)
    {
        c.entry.store(nullptr, std::memory_order_release);
        count.store(count.load(std::memory_order_relaxed) - 1, std::memory_order_relaxed);
        retireEntry(e);
    }

    // Writer: the first never-used cell on the probe path of tag.
    static size_t emptyCell(const Table* t, uint64_t tag) noexcept
    {
        const Cell* cells = t->cells();
        size_t i = tag & t->mask;
        while (cells[i].tag.load(std::memory_order_relaxed) != 0)
            i = (i + 1) & t->mask;
        return i;
    }

    // Writer: moves every live entry into a fresh table (doubled when more than a quarter full) and retires the old one.
    void rebuild()
    {
        Table* old  = table.load(std::memory_order_relaxed);
        const size_t live = count.load(std::memory_order_relaxed);
        const size_t cap  = (live * 4 > old->capacity() && old->capacity() < kMaxCapacity) ? old->capacity() * 2 : old->capacity();
        Table* next = Table::make(cap);

        const Cell* from = old->cells();
        Cell* to         = next->cells();
        for (size_t i = 0; i < old->capacity(); ++i)
        {
            Entry* e = from[i].entry.load(std::memory_order_relaxed);
            if (!e)
                continue;
            const uint64_t tag = from[i].tag.load(std::memory_order_relaxed);
            const size_t j     = emptyCell(next, tag);
            to[j].entry.store(e, std::memory_order_relaxed);
            to[j].tag.store(tag, std::memory_order_relaxed);
        }
        used = live;
        table.store(next, std::memory_order_release);
        retireTable(old);
    }

    // Writer: tables are big and rare, so a grace period is forced now instead of leaving them queued behind the next 128 retires.
    static void retireTable(Table* t) noexcept
    {
        utils::RCU::retire(&Table::destroy, t);
        utils::RCU::synchronize();
        utils::RCU::synchronize();
        utils::RCU::tryReclaim();
    }

    // Writer: inserts when absent, constructing the value in the entry from args; Assign also stores args[0] into an existing atomic.
    template<bool Assign, typename... Args>
    bool put(const Key& key, Args&&... args)
    {
        const uint64_t tag = tagOf(key);
        Table* t = table.load(std::memory_order_relaxed);
        Cell* cells = t->cells();

        constexpr size_t kNone = ~size_t{0};
        size_t reuse = kNone;
        for (size_t i = tag & t->mask;; i = (i + 1) & t->mask)
        {
            const uint64_t ct = cells[i].tag.load(std::memory_order_relaxed);
            if (ct == 0)
                break;
            Entry* e = cells[i].entry.load(std::memory_order_relaxed);
            if (!e)
            {
                if (reuse == kNone)
                    reuse = i;
                continue;
            }
            if (ct == tag && equal(e->key, key))
            {
                if constexpr (Assign)
                    e->value.store(Value(std::forward<Args>(args)...), std::memory_order_release);
                return false;
            }
        }

        size_t at = reuse;
        if (at == kNone)
        {
            if ((used + 1) * 100 >= t->capacity() * MaxLoadPercent)
            {
                rebuild();
                t     = table.load(std::memory_order_relaxed);
                cells = t->cells();
            }
            at = emptyCell(t, tag);
            ++used;
        }

        // The entry is filled before the release stores that publish it; the tag goes last.
        Entry* e = makeEntry(key, std::forward<Args>(args)...);
        cells[at].entry.store(e, std::memory_order_release);
        cells[at].tag.store(tag, std::memory_order_release);
        count.store(count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        return true;
    }

    std::atomic<Table*> table{nullptr};
    size_t used = 0;                                ///< Writer only: cells holding a tag (live entries plus tombstones).
    size_t initialCapacity;
    std::atomic<size_t> count{0};                   ///< Written by the writer only; atomic so readers may load it.
    [[no_unique_address]] Hash hasher;
    [[no_unique_address]] KeyEqual equal;
    Pool* pool;                                     ///< Entry storage; shared with entries pending RCU reclamation.
};

} // namespace types::lockfree

#endif // TYPES_LOCKFREE_UNORDERED_MAP_HPP
