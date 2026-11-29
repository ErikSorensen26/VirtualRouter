/**
 * @file FlatHashTable.hpp
 * @brief Open-addressing hash table core shared by FlatMap and FlatSet (SIMD group probing, selectable element storage).
 * @ingroup TYPES
 */

#ifndef TYPES_FLAT_HASH_TABLE_HPP
#define TYPES_FLAT_HASH_TABLE_HPP

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace types
{

namespace detail
{

/// @brief Words whose four identical bytes are the reduced hash, so the SSE2 compare takes one broadcast-from-memory.
inline constexpr auto flatMatchWords = [] {
    struct Table
    {
        alignas(64) std::uint32_t word[256];
    };
    Table table{};
    for (unsigned i = 0; i < 256; ++i)
    {
        const unsigned reducedByte = i < 2 ? i + 8 : i;
        table.word[i]             = static_cast<std::uint32_t>(reducedByte) * 0x01010101u;
    }
    return table;
}();

/**
 * @brief Metadata of one group of 15 element slots: a 16-byte word of 15 reduced hashes plus one overflow byte.
 * @ingroup TYPES
 *
 * Byte values: 0 marks an available slot, 1 is the sentinel (last group only) and every other value is the low byte of
 * a hash, remapped so that it is at least 2. Bytes 0..14 describe the 15 slots; byte 15 is the overflow byte, whose
 * bit `hash & 7` is set when an insertion of that hash found the group full and probed on.
 */
class FlatGroup
{
public:
    static constexpr size_t kSlots = 15;
    static constexpr unsigned char kAvailable = 0;
    static constexpr unsigned char kSentinel  = 1;

    /// @brief The metadata byte stored for @p hash; it keeps `hash & 7` intact so overflow bits line up.
    static unsigned char reduced(size_t hash) noexcept
    {
        const auto low = static_cast<unsigned char>(hash);
        return low < 2 ? static_cast<unsigned char>(low + 8) : low;
    }

    /// @brief Marks the reserved last slot of the last group.
    void setSentinel() noexcept { bytes[kSlots - 1] = kSentinel; }

    /// @brief Records the reduced hash of the element placed in @p pos.
    void set(size_t pos, size_t hash) noexcept { bytes[pos] = reduced(hash); }

    /// @brief Marks @p pos available again; the overflow byte is left alone.
    void reset(size_t pos) noexcept { bytes[pos] = 0; }

    /// @brief True when no element with @p hash has overflowed this group.
    bool notOverflowed(size_t hash) const noexcept { return (bytes[kSlots] & (1u << (hash & 7))) == 0; }

    /// @brief Records that an element with @p hash overflowed this group.
    void markOverflow(size_t hash) noexcept { bytes[kSlots] |= static_cast<unsigned char>(1u << (hash & 7)); }

    /// @brief True when @p pos holds the end-of-table sentinel.
    bool isSentinel(size_t pos) const noexcept { return bytes[pos] == kSentinel; }

    /// @brief Marks the metadata byte at @p pc available again.
    static void resetByte(unsigned char* pc) noexcept { *pc = kAvailable; }

    /// @brief Records the reduced hash of the element just constructed at @p pc.
    static void setByte(unsigned char* pc, size_t hash) noexcept { *pc = reduced(hash); }

    /// @brief Bit mask of the slots whose reduced hash equals that of @p hash (bits 0..14).
    int match(size_t hash) const noexcept
    {
#if defined(__SSE2__)
        const __m128i needle =
            _mm_set1_epi32(static_cast<int>(flatMatchWords.word[static_cast<unsigned char>(hash)]));
        const __m128i word = _mm_load_si128(reinterpret_cast<const __m128i*>(bytes));
        return _mm_movemask_epi8(_mm_cmpeq_epi8(word, needle)) & 0x7FFF;
#else
        const unsigned char value = reduced(hash);
        int mask = 0;
        for (size_t i = 0; i < kSlots; ++i)
            if (bytes[i] == value) mask |= 1 << i;
        return mask;
#endif
    }

    /// @brief Bit mask of the available slots (bits 0..14).
    int matchAvailable() const noexcept
    {
#if defined(__SSE2__)
        const __m128i word = _mm_load_si128(reinterpret_cast<const __m128i*>(bytes));
        return _mm_movemask_epi8(_mm_cmpeq_epi8(word, _mm_setzero_si128())) & 0x7FFF;
#else
        int mask = 0;
        for (size_t i = 0; i < kSlots; ++i)
            if (bytes[i] == 0) mask |= 1 << i;
        return mask;
#endif
    }

    /// @brief Bit mask of the occupied slots (bits 0..14), sentinel included.
    int matchOccupied() const noexcept { return (~matchAvailable()) & 0x7FFF; }

    /**
     * @brief Tests whether the element that owned the metadata byte at @p pos may have caused an overflow.
     * @param pos Pointer to a slot's metadata byte inside a group.
     * @return True if the group's overflow bit for that hash is set.
     */
    static bool maybeCausedOverflow(const unsigned char* pos) noexcept
    {
        const auto offset = reinterpret_cast<uintptr_t>(pos) & 15;
        const auto* group = reinterpret_cast<const FlatGroup*>(pos - offset);
        return !group->notOverflowed(*pos);
    }

private:
    alignas(16) unsigned char bytes[16];
};

/// @brief Two zeroed groups a table with no allocation points at; `hash >> 63` may select either.
alignas(16) inline unsigned char flatDummyCtrl[32] = {};

/// @brief Bit mask of the occupied slots of group @p g; the last group's reserved slot is masked out.
inline int flatOccupiedMask(const unsigned char* ctrl, size_t groups, size_t g) noexcept
{
    const int occupied = reinterpret_cast<const FlatGroup*>(ctrl)[g].matchOccupied();
    return g + 1 == groups ? occupied & 0x3FFF : occupied;
}

/// @brief Power-of-two group count able to hold @p capacity elements (reserving the final sentinel slot).
inline size_t flatGroupsFor(size_t capacity) noexcept
{
    const size_t groups = (capacity + FlatGroup::kSlots) / FlatGroup::kSlots;
    return std::bit_ceil(groups < 2 ? 2 : groups);
}

/// @brief Triangular-number quadratic probe over a power-of-two group range.
class FlatProbe
{
public:
    explicit FlatProbe(size_t start) noexcept : pos(start) {}

    /// @brief Current group index.
    size_t get() const noexcept { return pos; }

    /**
     * @brief Advances to the next group.
     * @param mask Group count minus one.
     * @return False once every group has been visited.
     */
    bool next(size_t mask) noexcept
    {
        ++step;
        pos = (pos + step) & mask;
        return step <= mask;
    }

private:
    size_t pos;
    size_t step = 0;
};

/// @brief The control bytes and slot array of one table generation.
template<typename Slot>
struct FlatArrays
{
    size_t mask           = 0;    ///< Group count minus one.
    size_t shift          = 63;   ///< `size_t` bits minus log2(group count); positions are `hash >> shift`.
    size_t capacity       = 0;    ///< Usable element slots.
    unsigned char* ctrl   = flatDummyCtrl;
    Slot* slots           = nullptr;
    void* block           = nullptr;  ///< Single allocation backing @c ctrl and @c slots; null for the dummy arrays.

    /// @brief Alignment of the combined allocation; the control bytes start 16-aligned inside it.
    static constexpr size_t kAlign = alignof(Slot) > 16 ? alignof(Slot) : 16;

    size_t groups() const noexcept { return mask + 1; }

    FlatGroup& group(size_t i) noexcept { return reinterpret_cast<FlatGroup*>(ctrl)[i]; }
    const FlatGroup& group(size_t i) const noexcept { return reinterpret_cast<const FlatGroup*>(ctrl)[i]; }

    /// @brief The arrays of a table that has never allocated: two zeroed dummy groups.
    static FlatArrays empty() noexcept { return FlatArrays{0, 63, 0, flatDummyCtrl, nullptr, nullptr}; }

    /**
     * @brief Allocates the slots and the control bytes in one block, slots first.
     * @param groups Power-of-two group count, at least 2.
     * @return The initialized arrays; the last group's last slot is the sentinel.
     */
    static FlatArrays make(size_t groups)
    {
        FlatArrays a;
        a.mask            = groups - 1;
        a.shift           = sizeof(size_t) * 8 - static_cast<unsigned>(std::countr_zero(groups));
        a.capacity        = groups * FlatGroup::kSlots - 1;
        const size_t slotsBytes = groups * FlatGroup::kSlots * sizeof(Slot);
        const size_t ctrlAt     = (slotsBytes + 15) & ~size_t{15};
        const size_t ctrlBytes  = groups * 16;
        const size_t bytes      = (ctrlAt + ctrlBytes + kAlign - 1) & ~(kAlign - 1);
        a.block           = ::operator new(bytes, std::align_val_t{kAlign});
        a.slots           = static_cast<Slot*>(a.block);
        a.ctrl            = static_cast<unsigned char*>(a.block) + ctrlAt;
        std::memset(a.ctrl, 0, ctrlBytes);
        a.group(groups - 1).setSentinel();
        return a;
    }

    /// @brief Frees the arrays; the dummy arrays of an empty table are left alone.
    static void destroy(FlatArrays& a) noexcept
    {
        if (!a.block)
            return;
        ::operator delete(a.block, std::align_val_t{kAlign});
        a.block = nullptr;
    }
};

/// @brief Warms the first cache lines of a group's slot block before its keys are compared.
inline void flatPrefetch(const void* base, size_t elementSize) noexcept
{
#if defined(__GNUC__) || defined(__clang__)
    const char* p0 = static_cast<const char*>(base);
    const char* p1 = p0 + elementSize * FlatGroup::kSlots / 2;
    for (; p0 < p1; p0 += 64)
        __builtin_prefetch(p0);
#else
    (void)base;
    (void)elementSize;
#endif
}

} // namespace detail

/**
 * @brief Inline element storage: each element lives in its slot and moves when the table grows.
 *
 * This is the boost::unordered_flat_map layout and the fastest one. Pointers and references to an element are
 * invalidated by any insert, by erase and by rehash.
 *
 * @tparam Value Element type; move- or copy-constructible.
 */
template<typename Value>
class FlatInlineStorage
{
public:
    struct Slot
    {
        alignas(Value) unsigned char raw[sizeof(Value)];
    };

    /// @brief Elements are constructed in, moved between and destroyed in their slots.
    static constexpr bool kMovesElements = true;

    /// @brief The element held by @p s; only valid while the slot is occupied.
    static Value* address(Slot& s) noexcept { return std::launder(reinterpret_cast<Value*>(s.raw)); }

    /// @brief The element held by @p s; only valid while the slot is occupied.
    static const Value* address(const Slot& s) noexcept { return std::launder(reinterpret_cast<const Value*>(s.raw)); }

    /**
     * @brief Constructs the element of @p s in place.
     * @param s Slot to construct into.
     * @param args Constructor arguments.
     * @return Pointer to the new element.
     */
    template<typename... Args>
    Value* construct(Slot& s, Args&&... args)
    {
        return ::new (static_cast<void*>(s.raw)) Value(std::forward<Args>(args)...);
    }

    /// @brief Destroys the element held by @p s.
    void destroy(Slot& s) noexcept { address(s)->~Value(); }

    /**
     * @brief Constructs in @p to an element equivalent to the one in @p from; @p from is left moved-from.
     * @param from Slot to copy or move from.
     * @param to Slot to construct into.
     */
    void transfer(Slot& from, Slot& to)
    {
        if constexpr (std::is_nothrow_move_constructible_v<Value> || !std::is_copy_constructible_v<Value>)
            ::new (static_cast<void*>(to.raw)) Value(std::move(*address(from)));
        else
            ::new (static_cast<void*>(to.raw)) Value(*address(from));
    }

    /// @brief Releases storage; a flat inline table owns nothing beyond its slot array.
    void reset() noexcept {}
};

/**
 * @brief Reference-stable element storage: elements live in fixed blocks that never move, slots hold pointers.
 *
 * A pointer or reference to an element stays valid until that element is erased or the table is cleared. Growth and
 * rehash only rewrite the control bytes, so they never touch the elements. The cost is one pointer per slot plus a
 * block allocator, and an indirection on every element access.
 *
 * @tparam Value Element type; constructed in place, never moved.
 */
template<typename Value>
class FlatStableStorage
{
public:
    using Slot = Value*;

    /// @brief Elements stay where they were constructed; the table only relinks pointers.
    static constexpr bool kMovesElements = false;

    /// @brief Elements per allocation block; blocks are never resized.
    static constexpr size_t kBlockElements = 64;

    FlatStableStorage() = default;
    FlatStableStorage(FlatStableStorage&&) noexcept = default;
    FlatStableStorage& operator=(FlatStableStorage&&) noexcept = default;
    FlatStableStorage(const FlatStableStorage&) = delete;
    FlatStableStorage& operator=(const FlatStableStorage&) = delete;

    /// @brief The element pointed at by @p s; only valid while the slot is occupied.
    static Value* address(Slot& s) noexcept { return s; }

    /// @brief The element pointed at by @p s; only valid while the slot is occupied.
    static const Value* address(const Slot& s) noexcept { return s; }

    /**
     * @brief Allocates room for one element and constructs it in place.
     * @param s Slot that receives the new element's address.
     * @param args Constructor arguments.
     * @return Pointer to the new element.
     */
    template<typename... Args>
    Value* construct(Slot& s, Args&&... args)
    {
        void* mem = allocate();
        Value* value;
        try
        {
            value = ::new (mem) Value(std::forward<Args>(args)...);
        }
        catch (...)
        {
            freeSlots.push_back(static_cast<Value*>(mem));
            throw;
        }
        s = value;
        return value;
    }

    /// @brief Destroys the element of @p s and returns its storage to the block allocator.
    void destroy(Slot& s) noexcept
    {
        s->~Value();
        freeSlots.push_back(s);
        s = nullptr;
    }

    /// @brief Relinks the element held by @p from into @p to; the element itself does not move.
    void transfer(Slot& from, Slot& to) noexcept { to = from; }

    /// @brief Frees every block; all elements must already be destroyed.
    void reset() noexcept
    {
        for (void* block : blocks)
            ::operator delete(block, std::align_val_t{alignof(Value)});
        blocks.clear();
        freeSlots.clear();
        used = 0;
    }

private:
    void* allocate()
    {
        if (!freeSlots.empty())
        {
            Value* slot = freeSlots.back();
            freeSlots.pop_back();
            return slot;
        }
        if (blocks.empty() || used == kBlockElements)
        {
            blocks.push_back(::operator new(kBlockElements * sizeof(Value), std::align_val_t{alignof(Value)}));
            used = 0;
        }
        void* slot = static_cast<std::byte*>(blocks.back()) + used * sizeof(Value);
        ++used;
        return slot;
    }

    std::vector<void*> blocks;      ///< Allocated blocks, never moved or resized.
    std::vector<Value*> freeSlots;  ///< Destroyed elements' storage, ready for reuse.
    size_t used = 0;                ///< Elements carved from the last block.
};

namespace detail
{

/// @brief Extracts the key from a `std::pair<const Key, T>` element.
struct FlatPairKey
{
    template<typename Key, typename T>
    static const Key& get(const std::pair<const Key, T>& value) noexcept { return value.first; }
};

/// @brief Extracts the key from a set element, which is the key itself.
struct FlatSelfKey
{
    template<typename Value>
    static const Value& get(const Value& value) noexcept { return value; }
};

/// @brief The 64-bit multiplication mixer boost uses to spread weak hashes such as `std::hash<int>`.
inline size_t flatMix(size_t hash) noexcept
{
#if defined(__SIZEOF_INT128__)
    const __uint128_t product = static_cast<__uint128_t>(hash) * 0x9E3779B97F4A7C15ull;
    return static_cast<size_t>(product) ^ static_cast<size_t>(product >> 64);
#else
    size_t x = hash;
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ull;
    x ^= x >> 27; x *= 0x94d049bb133111ebull;
    return x ^ (x >> 31);
#endif
}

/**
 * @brief Open-addressing hash table with 15-slot groups and group-level quadratic probing.
 * @ingroup TYPES
 *
 * Shared core of @ref FlatMap and @ref FlatSet; not used directly. Elements are placed through the first available
 * slot of their hash's group and, when that group is full, of the groups following in the probe order. Each group
 * carries a 16-byte metadata word that a 128-bit SSE2 compare scans in one step, so a lookup compares keys only for
 * the slots whose reduced hash matches. Erased slots are marked available again, so there are no tombstones.
 *
 * The storage policy decides where elements live: `FlatInlineStorage` keeps them in their slots (fastest, references
 * invalidated by growth), `FlatStableStorage` in never-moved blocks (references stable until erase).
 *
 * @tparam Value     Element type stored in the table.
 * @tparam Key       Key type the table is searched by.
 * @tparam KeyOf     Extractors providing `const Key& get(const Value&)`.
 * @tparam Hash      Hash functor, `size_t(const Key&)`; its result is mixed, so a weak hash is fine.
 * @tparam KeyEqual  Equality functor, `bool(const Key&, const Key&)`.
 * @tparam StoragePolicy Template providing the slot type and element lifecycle for @p Value.
 */
template<
    typename Value,
    typename Key,
    typename KeyOf,
    typename Hash,
    typename KeyEqual,
    template<typename> class StoragePolicy
>
class FlatTable
{
public:
    using value_type = Value;
    using key_type   = Key;
    using size_type  = std::size_t;
    using hasher     = Hash;
    using key_equal  = KeyEqual;
    using Storage    = StoragePolicy<Value>;
    using Slot       = typename Storage::Slot;

    /// @brief Returned by index lookups when nothing was found.
    static constexpr size_type npos = ~size_type{0};

    /// @brief Where a probe settled: the element's slot and its group metadata byte.
    struct Location
    {
        const unsigned char* ctrl = nullptr;  ///< Metadata byte of the element.
        Slot* slot                = nullptr;  ///< The element's slot; null when nothing was found.

        /// @brief True when a slot was found.
        bool found() const noexcept { return slot != nullptr; }
    };

    template<bool Const>
    class basic_iterator;

    FlatTable() = default;

    /**
     * @brief Creates an empty table with the given functors.
     * @param h  Hash functor.
     * @param eq Equality functor.
     */
    FlatTable(Hash h, KeyEqual eq) : hashFn(std::move(h)), eqFn(std::move(eq)) {}

    FlatTable(const FlatTable&)            = delete;
    FlatTable& operator=(const FlatTable&) = delete;

    FlatTable(FlatTable&& other) noexcept
        : arrays(other.arrays), count(other.count), maxLoad(other.maxLoad), storage(std::move(other.storage)),
          hashFn(std::move(other.hashFn)), eqFn(std::move(other.eqFn))
    {
        other.arrays  = FlatArrays<Slot>::empty();
        other.count   = 0;
        other.maxLoad = 0;
    }

    FlatTable& operator=(FlatTable&& other)
    {
        if (this != &other)
        {
            releaseAll();
            arrays   = other.arrays;
            count    = other.count;
            maxLoad  = other.maxLoad;
            storage  = std::move(other.storage);
            hashFn   = std::move(other.hashFn);
            eqFn     = std::move(other.eqFn);
            other.arrays  = FlatArrays<Slot>::empty();
            other.count   = 0;
            other.maxLoad = 0;
        }
        return *this;
    }

    ~FlatTable() { releaseAll(); }

    /// @brief Number of elements.
    size_type size() const noexcept { return count; }

    /// @brief True when there are no elements.
    bool empty() const noexcept { return count == 0; }

    /// @brief Element slots available without growing.
    size_type capacity() const noexcept { return arrays.capacity; }

    /// @brief The hash functor.
    const Hash& hash_function() const noexcept { return hashFn; }

    /// @brief The equality functor.
    const KeyEqual& key_eq() const noexcept { return eqFn; }

    /**
     * @brief Mixed hash of @p key; used for group position and reduced hash alike.
     * @param key Key to hash.
     * @return The mixed 64-bit hash.
     */
    size_type hashOf(const Key& key) const noexcept { return flatMix(static_cast<size_type>(hashFn(key))); }

    /**
     * @brief Finds the slot holding @p key.
     * @param key  Key to look up.
     * @param hash Mixed hash of @p key, from @ref hashOf.
     * @return The group and slot, or a locator for which `found()` is false.
     */
    Location findLocator(const Key& key, size_type hash) const noexcept
    {
        if (!arrays.slots)
            return {};
        FlatProbe probe(positionOf(hash));
        for (;;)
        {
            const size_type g         = probe.get();
            const unsigned char* base = arrays.ctrl + g * 16;
            const FlatGroup& grp      = arrays.group(g);
            int mask                  = grp.match(hash);
            if (mask)
            {
                Slot* slots = arrays.slots + g * FlatGroup::kSlots;
                flatPrefetch(slots, sizeof(Slot));
                do
                {
                    const auto n = static_cast<unsigned>(std::countr_zero(static_cast<unsigned>(mask)));
                    if (eqFn(key, KeyOf::get(*Storage::address(slots[n]))))
                        return {base + n, slots + n};
                    mask &= mask - 1;
                } while (mask);
            }
            if (grp.notOverflowed(hash)) [[likely]]
                return {};
            if (!probe.next(arrays.mask))
                return {};
        }
    }

    /// @brief The element @p loc points at.
    Value& valueAt(Location loc) noexcept { return *Storage::address(*loc.slot); }

    /// @brief The element @p loc points at.
    const Value& valueAt(Location loc) const noexcept { return *Storage::address(*loc.slot); }

    /**
     * @brief Inserts an element for @p key unless the key is present.
     *
     * @p build constructs the element in a slot; it runs only when the key is absent, and only after any growth the
     * insert needs. If it throws, the table is unchanged.
     *
     * @param key   Key to insert.
     * @param build Callable receiving the target `Slot&`.
     * @return The slot's locator and true when inserted; the existing slot's locator and false otherwise.
     */
    template<typename Builder>
    std::pair<Location, bool> insertKeyed(const Key& key, Builder&& build)
    {
        const size_type hash = hashOf(key);
        Location loc         = findLocator(key, hash);
        if (loc.found())
            return {loc, false};

        if (count >= maxLoad)
            grow();

        loc = placeIndex(arrays, hash);
        build(*loc.slot);
        FlatGroup::setByte(const_cast<unsigned char*>(loc.ctrl), hash);
        ++count;
        return {loc, true};
    }

    /// @brief Constructs an element in slot @p s through the storage policy.
    template<typename... Args>
    Value* construct(Slot& s, Args&&... args)
    {
        return storage.construct(s, std::forward<Args>(args)...);
    }

    /**
     * @brief Removes the element whose key is @p key.
     * @param key Key to remove.
     * @return 1 when an element was erased, 0 otherwise.
     */
    size_type eraseKey(const Key& key)
    {
        const Location loc = findLocator(key, hashOf(key));
        if (!loc.found())
            return 0;
        eraseAt(loc.ctrl, loc.slot);
        return 1;
    }

    /// @brief Removes the element whose metadata byte is @p ctrlByte and whose slot is @p slot.
    void eraseAt(const unsigned char* ctrlByte, Slot* slot)
    {
        storage.destroy(*slot);
        if (FlatGroup::maybeCausedOverflow(ctrlByte))
            if (maxLoad != 0)
                --maxLoad;
        FlatGroup::resetByte(const_cast<unsigned char*>(ctrlByte));
        --count;
    }

    /// @brief Removes every element; the table keeps no storage afterwards.
    void clear()
    {
        if (arrays.slots)
        {
            forEachLive(arrays, [&](Slot& s) { storage.destroy(s); });
            FlatArrays<Slot>::destroy(arrays);
        }
        storage.reset();
        arrays   = FlatArrays<Slot>::empty();
        count    = 0;
        maxLoad  = 0;
    }

    /**
     * @brief Ensures room for @p n elements without growing.
     * @param n Wanted element count.
     */
    void reserve(size_type n)
    {
        if (n <= arrays.capacity)
            return;
        rehashTo(flatGroupsFor(static_cast<size_type>(static_cast<float>(n) / kMaxLoad)));
    }

    /// @brief Iterator to the first element.
    basic_iterator<false> begin() noexcept { return first<false>(); }

    /// @brief End marker.
    basic_iterator<false> end() noexcept { return {}; }

    /// @brief Iterator to the first element.
    basic_iterator<true> begin() const noexcept { return first<true>(); }

    /// @brief End marker.
    basic_iterator<true> end() const noexcept { return {}; }

    /// @brief Iterator to the element @p loc points at.
    template<bool Const>
        requires(!Const)
    basic_iterator<Const> iteratorAt(Location loc) noexcept
    {
        return basic_iterator<Const>(loc.ctrl, loc.slot);
    }

    /// @brief Iterator to the element @p loc points at.
    template<bool Const>
        requires Const
    basic_iterator<Const> iteratorAt(Location loc) const noexcept
    {
        return basic_iterator<Const>(loc.ctrl, loc.slot);
    }

    /**
     * @brief Removes the element @p pos points at.
     * @param pos Iterator to the element.
     * @return Iterator to the element after it.
     */
    template<bool Const>
    basic_iterator<Const> eraseIterator(basic_iterator<Const> pos) noexcept
    {
        basic_iterator<Const> next = pos;
        ++next;
        eraseAt(pos.ctrl, pos.slot);
        return next;
    }

    /// @brief Exchanges the contents of two tables.
    void swap(FlatTable& other) noexcept
    {
        using std::swap;
        swap(arrays, other.arrays);
        swap(count, other.count);
        swap(maxLoad, other.maxLoad);
        swap(storage, other.storage);
        swap(hashFn, other.hashFn);
        swap(eqFn, other.eqFn);
    }

private:
    static constexpr float kMaxLoad = 0.875f;

    size_type positionOf(size_type hash) const noexcept { return hash >> arrays.shift; }

    static size_type initialMaxLoad(size_type capacity) noexcept
    {
        return capacity <= 2 * FlatGroup::kSlots - 1 ? capacity
                                                     : static_cast<size_type>(kMaxLoad * static_cast<float>(capacity));
    }

    /// @brief The first available slot on @p hash's probe path; the table must have one.
    static Location placeIndex(FlatArrays<Slot>& a, size_type hash) noexcept
    {
        FlatProbe probe(hash >> a.shift);
        for (;;)
        {
            const size_type g        = probe.get();
            const unsigned char* ctrl = a.ctrl + g * 16;
            FlatGroup& grp            = a.group(g);
            const int mask            = grp.matchAvailable();
            if (mask)
            {
                const auto n = static_cast<unsigned>(std::countr_zero(static_cast<unsigned>(mask)));
                return {ctrl + n, a.slots + g * FlatGroup::kSlots + n};
            }
            grp.markOverflow(hash);
            probe.next(a.mask);
        }
    }

    /// @brief Runs @p fn on every live slot of @p a.
    template<typename Fn>
    static void forEachLive(FlatArrays<Slot>& a, Fn&& fn)
    {
        if (!a.slots)
            return;
        for (size_type g = 0, groups = a.groups(); g < groups; ++g)
        {
            int mask = flatOccupiedMask(a.ctrl, groups, g);
            while (mask)
            {
                const auto bit = static_cast<size_type>(std::countr_zero(static_cast<unsigned>(mask)));
                fn(a.slots[g * FlatGroup::kSlots + bit]);
                mask &= mask - 1;
            }
        }
    }

    // Writer: rebuilds into twice-ish as many groups, unless an anti-drift max-load cut needs more.
    void grow()
    {
        const size_type wanted   = count + count / 61 + 1;
        size_type groups         = flatGroupsFor(static_cast<size_type>(static_cast<float>(wanted) / kMaxLoad));
        if (groups <= arrays.groups())
            groups = arrays.groups() * 2;
        rehashTo(groups);
    }

    // Writer: moves every element into fresh arrays of @p groups power-of-two groups.
    void rehashTo(size_type groups)
    {
        FlatArrays<Slot> next = FlatArrays<Slot>::make(groups);
        try
        {
            forEachLive(arrays, [&](Slot& src) {
                const size_type hash = hashOf(KeyOf::get(*Storage::address(src)));
                const Location loc   = placeIndex(next, hash);
                storage.transfer(src, *loc.slot);
                FlatGroup::setByte(const_cast<unsigned char*>(loc.ctrl), hash);
            });
        }
        catch (...)
        {
            if constexpr (Storage::kMovesElements)
                forEachLive(next, [&](Slot& s) { storage.destroy(s); });
            FlatArrays<Slot>::destroy(next);
            throw;
        }

        if constexpr (Storage::kMovesElements)
            forEachLive(arrays, [&](Slot& s) { storage.destroy(s); });
        FlatArrays<Slot>::destroy(arrays);
        arrays  = next;
        maxLoad = initialMaxLoad(arrays.capacity);
    }

    void releaseAll() noexcept
    {
        if (!arrays.slots)
            return;
        forEachLive(arrays, [&](Slot& s) { storage.destroy(s); });
        FlatArrays<Slot>::destroy(arrays);
        storage.reset();
        arrays  = FlatArrays<Slot>::empty();
        count   = 0;
        maxLoad = 0;
    }

    template<bool Const>
        requires(!Const)
    basic_iterator<Const> first() noexcept
    {
        basic_iterator<Const> it(arrays.ctrl, arrays.slots);
        if (arrays.slots)
            it.seekFirst();
        return it;
    }

    template<bool Const>
        requires Const
    basic_iterator<Const> first() const noexcept
    {
        basic_iterator<Const> it(arrays.ctrl, arrays.slots);
        if (arrays.slots)
            it.seekFirst();
        return it;
    }

    FlatArrays<Slot> arrays;
    size_type count   = 0;
    size_type maxLoad = 0;
    Storage storage;
    [[no_unique_address]] Hash hashFn{};
    [[no_unique_address]] KeyEqual eqFn{};
};

/**
 * @brief Iterator over a @ref FlatTable; constness selects a mutable or read-only element view.
 * @tparam Const True for a read-only iterator.
 */
template<
    typename Value,
    typename Key,
    typename KeyOf,
    typename Hash,
    typename KeyEqual,
    template<typename> class StoragePolicy
>
template<bool Const>
class FlatTable<Value, Key, KeyOf, Hash, KeyEqual, StoragePolicy>::basic_iterator
{
public:
    using value_type        = Value;
    using difference_type   = std::ptrdiff_t;
    using reference         = std::conditional_t<Const, const Value&, Value&>;
    using pointer           = std::conditional_t<Const, const Value*, Value*>;
    using iterator_category = std::forward_iterator_tag;
    using iterator_concept  = std::forward_iterator_tag;

    basic_iterator() = default;

    /// @brief Mutable-to-const conversion; a template so it never replaces the copy constructor.
    template<bool C = Const>
        requires C
    basic_iterator(const basic_iterator<false>& other) noexcept : ctrl(other.ctrl), slot(other.slot) {}

    /// @brief The element the iterator points at.
    reference operator*() const noexcept { return *element(); }

    /// @brief The element the iterator points at.
    pointer operator->() const noexcept { return element(); }

    /// @brief Advances to the next element.
    basic_iterator& operator++() noexcept
    {
        advance();
        return *this;
    }

    /// @brief Advances to the next element.
    basic_iterator operator++(int) noexcept
    {
        basic_iterator prior = *this;
        advance();
        return prior;
    }

    template<bool Other>
    bool operator==(const basic_iterator<Other>& other) const noexcept { return slot == other.slot; }

    template<bool Other>
    bool operator!=(const basic_iterator<Other>& other) const noexcept { return slot != other.slot; }

    /// @brief True once past the last element.
    bool operator==(std::default_sentinel_t) const noexcept { return slot == nullptr; }

private:
    friend class FlatTable<Value, Key, KeyOf, Hash, KeyEqual, StoragePolicy>;
    template<bool>
    friend class basic_iterator;

    /// @brief Iterator at @p element, whose metadata byte is @p ctrlByte.
    basic_iterator(const unsigned char* ctrlByte, Slot* element) noexcept : ctrl(ctrlByte), slot(element) {}

    pointer element() const noexcept
    {
        if constexpr (Const)
            return Storage::address(static_cast<const Slot&>(*slot));
        else
            return Storage::address(*slot);
    }

    /// @brief Walks to the next occupied slot, or to the end at the sentinel.
    void advance() noexcept
    {
        for (;;)
        {
            ++slot;
            if ((reinterpret_cast<uintptr_t>(ctrl) & 15) == FlatGroup::kSlots - 1)
            {
                ctrl += 2;  // Last slot of the group: the next group starts 2 metadata bytes on.
                break;
            }
            ++ctrl;
            if (*ctrl == FlatGroup::kAvailable)
                continue;
            if (*ctrl == FlatGroup::kSentinel)
                slot = nullptr;
            return;
        }

        for (;;)
        {
            const auto* group = reinterpret_cast<const FlatGroup*>(reinterpret_cast<uintptr_t>(ctrl) & ~uintptr_t{15});
            const int mask    = group->matchOccupied();
            if (mask)
            {
                const auto n = static_cast<size_type>(std::countr_zero(static_cast<unsigned>(mask)));
                if (group->isSentinel(n))
                    slot = nullptr;
                else
                {
                    ctrl += n;
                    slot += n;
                }
                return;
            }
            ctrl += 16;
            slot += FlatGroup::kSlots;
        }
    }

    /// @brief Positions the iterator at the first occupied slot from group 0.
    void seekFirst() noexcept
    {
        for (;;)
        {
            const auto* group = reinterpret_cast<const FlatGroup*>(reinterpret_cast<uintptr_t>(ctrl) & ~uintptr_t{15});
            const int mask    = group->matchOccupied();
            if (mask)
            {
                const auto n = static_cast<size_type>(std::countr_zero(static_cast<unsigned>(mask)));
                if (group->isSentinel(n))
                    slot = nullptr;
                else
                {
                    ctrl += n;
                    slot += n;
                }
                return;
            }
            ctrl += 16;
            slot += FlatGroup::kSlots;
        }
    }

    const unsigned char* ctrl = nullptr;  ///< Metadata byte of the current element.
    Slot* slot                = nullptr;  ///< Current element slot; null marks the end.
};

} // namespace detail

} // namespace types

#endif // TYPES_FLAT_HASH_TABLE_HPP
