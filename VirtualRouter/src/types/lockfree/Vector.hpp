/**
 * @file Vector.hpp
 * @brief Single-writer, lock-free-reader, growable, index-addressed vector of atomic values (segmented storage, RCU reclamation).
 * @ingroup TYPES
 */

#ifndef TYPES_LOCKFREE_VECTOR_HPP
#define TYPES_LOCKFREE_VECTOR_HPP

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#include <RCU.hpp>

namespace types::lockfree
{

/**
 * @brief Vector with one writer thread and any number of lock-free readers; elements are `std::atomic<T>`.
 * @ingroup TYPES
 *
 * Reads (load, visit, at, iteration, size) are lock-free from any thread. Growth and reset (pushBack, reserve, clear)
 * must all come from ONE thread at a time. Element updates (store, compareExchange, a visited atomic) are safe from
 * any thread, since they touch only the element.
 *
 * ## Structure
 * Elements live in segments: segment s holds `FirstSegment << s` elements, so index i maps to a fixed
 * (segment, offset) forever. Segments are allocated on demand and never copied or moved, which matters because
 * elements are atomics other threads may be writing: a copy-on-grow vector would lose any store that hits the old
 * buffer after the copy. A reference to element i stays valid until the next @ref clear.
 *
 * ## Publication
 * pushBack stores the value, then publishes the new size with a release store; a reader that acquires a size sees
 * every element below it fully written.
 *
 * ## Memory (RCU)
 * RCU is used only to reclaim memory. All storage hangs off one `Table`; @ref clear publishes a fresh empty table
 * and retires the old one (all its segments) through `utils::RCU`.
 *
 * @warning A pointer from @ref at is only valid while the CALLER holds a `utils::RCU::Guard`; prefer @ref visit.
 * @warning Never call clear while holding a `utils::RCU::Guard`, including inside a @ref visit callback or while an
 *          @ref iterator is alive: it retires storage, and `utils::RCU::retire` can run `synchronize()`.
 *
 * @tparam T                Element type held as `std::atomic<T>`; trivially copyable and always lock-free.
 * @tparam FirstSegmentBits log2 of the first segment's element count.
 */
template<typename T, unsigned FirstSegmentBits = 4>
class Vector
{
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable (held as std::atomic<T>)");
    static_assert(std::atomic<T>::is_always_lock_free, "std::atomic<T> must be lock-free");
    static_assert(FirstSegmentBits < 32, "FirstSegmentBits too large");

    static constexpr size_t   kFirst       = size_t{1} << FirstSegmentBits;
    static constexpr unsigned kMaxSegments = 63 - FirstSegmentBits;

    struct Table
    {
        std::atomic<size_t> size{0};                    ///< Published element count.
        std::atomic<std::atomic<T>*> segs[kMaxSegments]{};

        ~Table()
        {
            for (auto& s : segs)
                delete[] s.load(std::memory_order_relaxed);
        }
    };

    struct Location
    {
        unsigned seg;
        size_t   off;
    };

public:
    Vector() : table(new Table) {}

    /**
     * @brief Creates a vector with storage pre-allocated for @p n elements.
     * @param n Capacity to reserve (size stays 0).
     */
    explicit Vector(size_t n) : Vector() { reserve(n); }

    ~Vector() { delete table.load(std::memory_order_relaxed); }

    Vector(const Vector&)            = delete;
    Vector& operator=(const Vector&) = delete;
    Vector(Vector&&)                 = delete;
    Vector& operator=(Vector&&)      = delete;

    /**
     * @brief Appends @p value. Writer thread only.
     * @param value Value stored into the new element.
     * @return Index of the new element.
     */
    size_t pushBack(T value)
    {
        Table* t = table.load(std::memory_order_relaxed);
        const size_t i = t->size.load(std::memory_order_relaxed);
        const Location loc = locate(i);
        ensureSegment(t, loc.seg)[loc.off].store(value, std::memory_order_relaxed);
        t->size.store(i + 1, std::memory_order_release);
        return i;
    }

    /**
     * @brief Atomically loads element @p i.
     * @param i Index.
     * @param[out] out Receives the value when @p i is in range; untouched otherwise.
     * @return True if @p i is in range.
     */
    bool load(size_t i, T& out) const noexcept
    {
        return visit(i, [&](const std::atomic<T>& c) { out = c.load(std::memory_order_acquire); });
    }

    /**
     * @brief Atomically stores @p value into element @p i.
     * @param i Index.
     * @param value Value to store.
     * @return True if @p i was in range and the store happened.
     */
    bool store(size_t i, T value) noexcept
    {
        return visit(i, [&](std::atomic<T>& c) { c.store(value, std::memory_order_release); });
    }

    /**
     * @brief Atomic compare-and-swap on element @p i.
     * @param i Index.
     * @param[in,out] expected Value expected; on failure receives the current value.
     * @param desired Value stored on success.
     * @return True if @p i was in range and the swap succeeded.
     */
    bool compareExchange(size_t i, T& expected, T desired) noexcept
    {
        bool swapped = false;
        visit(i, [&](std::atomic<T>& c) {
            swapped = c.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
        });
        return swapped;
    }

    /**
     * @brief Runs @p fn on element @p i's atomic while an RCU guard keeps the storage alive.
     * @param i  Index.
     * @param fn Callable taking `std::atomic<T>&`; must not keep the reference.
     * @return True if @p i was in range and @p fn ran.
     */
    template<typename Fn>
    bool visit(size_t i, Fn&& fn) const
    {
        utils::RCU::Guard guard;
        std::atomic<T>* c = at(i);
        if (!c)
            return false;
        std::forward<Fn>(fn)(*c);
        return true;
    }

    /**
     * @brief Returns element @p i's atomic without taking a guard.
     * @param i Index.
     * @return Pointer to the element, or nullptr if out of range.
     * @warning The caller MUST hold a `utils::RCU::Guard` across the call and every use of the result.
     */
    std::atomic<T>* at(size_t i) const noexcept
    {
        Table* t = table.load(std::memory_order_acquire);
        if (i >= t->size.load(std::memory_order_acquire))
            return nullptr;
        const Location loc = locate(i);
        return &t->segs[loc.seg].load(std::memory_order_acquire)[loc.off];
    }

    /**
     * @brief Iterator over the elements below the size seen when it was created; it holds one
     *        `utils::RCU::Guard` for as long as it lives.
     *
     * Keep it to one thread and one loop: while it lives its guard holds back reclamation, and clear must not run on
     * its thread.
     */
    class iterator
    {
    public:
        using value_type      = std::atomic<T>;
        using difference_type = std::ptrdiff_t;
        using reference       = std::atomic<T>&;
        using pointer         = std::atomic<T>*;

        // A copy takes its own (nested) guard, since a guard cannot be shared.
        iterator(const iterator& o) noexcept : t(o.t), i(o.i), n(o.n) {}
        iterator(iterator&&) noexcept = default;
        iterator& operator=(const iterator& o) noexcept { t = o.t; i = o.i; n = o.n; return *this; }
        iterator& operator=(iterator&&) noexcept = default;

        std::atomic<T>& operator*() const noexcept
        {
            const Location loc = locate(i);
            return t->segs[loc.seg].load(std::memory_order_acquire)[loc.off];
        }
        std::atomic<T>* operator->() const noexcept { return &**this; }

        iterator& operator++() noexcept { ++i; return *this; }

        /// @brief Index of the current element.
        size_t index() const noexcept { return i; }

        bool operator==(std::default_sentinel_t) const noexcept { return i >= n; }

    private:
        friend class Vector;

        // The guard is declared first, so it is taken before the table is read.
        explicit iterator(const std::atomic<Table*>& table) noexcept
            : t(table.load(std::memory_order_acquire)), i(0), n(t->size.load(std::memory_order_acquire)) {}

        utils::RCU::Guard guard;
        Table* t;
        size_t i;
        size_t n;
    };

    /// @brief Iterator at element 0; holds an RCU guard until it is destroyed.
    iterator begin() const noexcept { return iterator(table); }

    /// @brief End marker; holds no guard.
    std::default_sentinel_t end() const noexcept { return {}; }

    /**
     * @brief Pre-allocates segments covering indices `[0, n)`. Writer thread only.
     * @param n Element count to cover.
     */
    void reserve(size_t n)
    {
        if (n == 0)
            return;
        Table* t = table.load(std::memory_order_relaxed);
        const unsigned last = locate(n - 1).seg;
        for (unsigned s = 0; s <= last; ++s)
            ensureSegment(t, s);
    }

    /// @brief Empties the vector; every index handed out before becomes invalid. Writer thread only; never under an RCU guard.
    void clear()
    {
        Table* old = table.exchange(new Table, std::memory_order_acq_rel);
        utils::RCU::retireObject(old);
    }

    /// @brief Published element count.
    size_t size() const noexcept
    {
        utils::RCU::Guard guard;
        return table.load(std::memory_order_acquire)->size.load(std::memory_order_acquire);
    }

    bool empty() const noexcept { return size() == 0; }

private:
    static constexpr Location locate(size_t i) noexcept
    {
        const uint64_t j = i + kFirst;
        const unsigned s = static_cast<unsigned>(std::bit_width(j)) - 1 - FirstSegmentBits;
        return {s, static_cast<size_t>(j - (uint64_t{kFirst} << s))};
    }

    // Writer: segment s of t, allocating and publishing it on first use.
    static std::atomic<T>* ensureSegment(Table* t, unsigned s)
    {
        std::atomic<T>* seg = t->segs[s].load(std::memory_order_relaxed);
        if (!seg)
        {
            seg = new std::atomic<T>[kFirst << s]();
            t->segs[s].store(seg, std::memory_order_release);
        }
        return seg;
    }

    std::atomic<Table*> table;
};

} // namespace types::lockfree

#endif // TYPES_LOCKFREE_VECTOR_HPP
