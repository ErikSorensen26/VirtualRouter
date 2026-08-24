/**
 * @file AtomicVector.hpp
 * @brief RCU-safe, index-addressed growable array for single-writer /
 *        multi-reader data structures that reference elements by position
 *        instead of by pointer.
 */

#ifndef ATOMIC_VECTOR_HPP
#define ATOMIC_VECTOR_HPP

#include <atomic>
#include <cstdint>
#include <cstddef>
#include <new>
#include <vector>
#include <utility>
#include <RCU.hpp>

namespace types
{

/**
 * @brief Growable contiguous storage for `T`, addressed by stable `uint32_t`
 *        index rather than by pointer, safe for concurrent readers under
 *        `utils::RCU::Guard` while a single writer grows/shrinks it.
 * @ingroup TYPES
 *
 * ## Motivation
 * A structure whose nodes reference each other by raw pointer (e.g. a trie
 * where `Node::child` is a `Node*`) can never safely reallocate its backing
 * storage: moving a node invalidates every pointer into it. Switching those
 * references to `uint32_t` indices into an `AtomicVector` removes that
 * constraint -- position `i` is still position `i` after a grow, because
 * growth transplants every live element into a new, larger buffer at the
 * same index before publishing it. This also gives elements created in the
 * same growth event genuine physical contiguity, which per-object heap
 * allocation (`new T` per node) cannot offer and a slab/pool allocator only
 * offers loosely (same slab, not necessarily adjacent, and only within one
 * slab's fixed capacity).
 *
 * @warning This is an unproven-in-practice primitive: a slab/pool allocator
 * built on the same "give related objects real physical locality" reasoning
 * was benchmarked against `LPCTrie` and found to be a net *regression*
 * (~14% slower lookups) versus plain per-node `new`/`delete`, despite the
 * locality argument sounding correct on paper. Benchmark any real use of
 * this class the same way (isolated core, 30-run comparison against the
 * pointer-based baseline) before trusting that it helps -- do not assume it
 * does just because the reasoning is the same shape as the trie's own
 * design comments.
 *
 * ## Architectural Role
 * Intended for structures like `LPCTrie` that currently reference nodes via
 * `Node*` and would need every such reference converted to `uint32_t` to
 * adopt this. Not a drop-in replacement for `std::vector<T>` -- there is no
 * `push_back`/`operator[]`-by-position-only API; `allocate()` chooses the
 * index (reusing a freed slot if one exists), and reclaimed slots are only
 * returned to the OS when the whole `AtomicVector` is destroyed.
 *
 * ## Lifecycle & Ownership
 * `allocate()` default-constructs a `T` in a free slot (growing storage
 * first if none exists) and returns its index. `release()` destroys the
 * element at that index and returns the slot to an internal free-list for
 * reuse by a later `allocate()` -- it does NOT shrink storage, so a churning
 * caller (repeated allocate/release) does not unboundedly grow, but also
 * never gives memory back until the whole `AtomicVector` is torn down.
 *
 * ## Concurrency Model
 * Single-writer, multiple-concurrent-readers, matching `LPCTrie`'s own
 * contract:
 * - `allocate()` / `release()` must only ever be called from one writer
 *   thread. Never call these from a reader path.
 * - `at()` is safe to call concurrently from any thread, but the caller
 *   MUST hold a live `utils::RCU::Guard` for the duration of use of the
 *   returned reference: growth retires the old backing storage through
 *   `utils::RCU::retire`, so a reader without a guard could dereference
 *   already-reclaimed memory if a grow happens mid-read.
 * - Growth (triggered by `allocate()` when the current storage is full)
 *   publishes the new storage with a release-store; a concurrent reader's
 *   `at()` either sees the old (still fully valid, still correctly sized)
 *   storage or the new one, never a partially-populated buffer.
 *
 * @tparam T Element type. Must be default-constructible. Not required to be
 *           trivially copyable -- growth move-constructs each live element
 *           into the new storage and destroys the original, rather than
 *           `memcpy`ing raw bytes (safe for types holding `std::atomic<...>`
 *           members, which are not trivially copyable).
 */
template<typename T>
class AtomicVector
{
public:
    static constexpr uint32_t kInvalidIndex = UINT32_MAX;

    AtomicVector() noexcept = default;

    ~AtomicVector()
    {
        Storage* s = storage_.load(std::memory_order_relaxed);
        if (s)
        {
            for (uint32_t i = 0; i < s->size; ++i)
                if (live_[i])
                    reinterpret_cast<T*>(&s->slots[i])->~T();
            freeStorage(s);
        }
    }

    AtomicVector(const AtomicVector&)            = delete;
    AtomicVector& operator=(const AtomicVector&) = delete;

    /**
     * @brief Default-constructs a `T` in a free slot and returns its index.
     *
     * Reuses a released slot if one is available; otherwise appends to the
     * current storage, growing (RCU-safe swap to a larger buffer) first if
     * the current storage is full. Writer-only -- see class-level
     * concurrency notes.
     */
    uint32_t allocate()
    {
        uint32_t idx;
        Storage* s;
        if (!freeList_.empty())
        {
            idx = freeList_.back();
            freeList_.pop_back();
            s = storage_.load(std::memory_order_relaxed);
        }
        else
        {
            s = storage_.load(std::memory_order_relaxed);
            if (!s || nextNew_ >= s->capacity)
                s = grow();
            idx = nextNew_++;
            s->size = nextNew_; // highest constructed-or-reserved index + 1
        }

        ::new (&s->slots[idx]) T();
        if (idx >= liveSize_)
        {
            live_.resize(idx + 1, false);
            liveSize_ = idx + 1;
        }
        live_[idx] = true;
        return idx;
    }

    /**
     * @brief Destroys the element at @p idx and returns the slot for reuse.
     * Writer-only -- see class-level concurrency notes.
     */
    void release(uint32_t idx) noexcept
    {
        Storage* s = storage_.load(std::memory_order_relaxed);
        if (!s || idx >= s->size || idx >= liveSize_ || !live_[idx]) return;
        reinterpret_cast<T*>(&s->slots[idx])->~T();
        live_[idx] = false;
        freeList_.push_back(idx);
    }

    /**
     * @brief Returns a reference to the element at @p idx in the current
     *        storage. Caller must hold a live `utils::RCU::Guard`.
     */
    T& at(uint32_t idx) noexcept
    {
        Storage* s = storage_.load(std::memory_order_acquire);
        return *reinterpret_cast<T*>(&s->slots[idx]);
    }
    const T& at(uint32_t idx) const noexcept
    {
        Storage* s = storage_.load(std::memory_order_acquire);
        return *reinterpret_cast<const T*>(&s->slots[idx]);
    }

private:
    static constexpr uint32_t kInitialCapacity = 64;

    struct Storage
    {
        uint32_t capacity;
        uint32_t size; ///< Number of slots that have ever been constructed (<= capacity).
        alignas(T) unsigned char slots[1][sizeof(T)]; ///< Flexible-array-style trailing storage.
    };

    static Storage* allocStorage(uint32_t capacity)
    {
        size_t bytes = offsetof(Storage, slots) + static_cast<size_t>(capacity) * sizeof(T);
        void* mem = ::operator new(bytes, std::align_val_t{alignof(Storage)});
        auto* s = static_cast<Storage*>(mem);
        s->capacity = capacity;
        s->size = 0;
        return s;
    }

    static void freeStorage(Storage* s) noexcept
    {
        ::operator delete(s, std::align_val_t{alignof(Storage)});
    }

    /**
     * @brief Grows to a new storage of double the current capacity (or
     *        `kInitialCapacity` if there is no storage yet), transplanting
     *        every live element (move-construct + destroy the original, not
     *        memcpy -- T may hold non-trivially-copyable atomics) into the
     *        same index in the new buffer, then publishes it and
     *        RCU-retires the old one.
     */
    Storage* grow()
    {
        Storage* oldStorage = storage_.load(std::memory_order_relaxed);
        uint32_t newCapacity = oldStorage ? oldStorage->capacity * 2 : kInitialCapacity;
        Storage* fresh = allocStorage(newCapacity);

        if (oldStorage)
        {
            for (uint32_t i = 0; i < oldStorage->size; ++i)
            {
                if (live_[i])
                {
                    T* src = reinterpret_cast<T*>(&oldStorage->slots[i]);
                    ::new (&fresh->slots[i]) T(std::move(*src));
                    src->~T();
                }
            }
            fresh->size = oldStorage->size;
        }

        storage_.store(fresh, std::memory_order_release);

        if (oldStorage)
        {
            auto deleter = [](void* ctx) noexcept {
                freeStorage(static_cast<Storage*>(ctx));
            };
            utils::RCU::retire(deleter, oldStorage);
        }

        return fresh;
    }

    std::atomic<Storage*> storage_{nullptr};
    uint32_t nextNew_ = 0; ///< Next never-used slot index in the current storage.

    // Writer-only bookkeeping (not accessed by at()/readers).
    std::vector<bool>     live_;      ///< live_[i] true iff slot i currently holds a constructed T.
    uint32_t              liveSize_ = 0;
    std::vector<uint32_t> freeList_;  ///< Released indices available for reuse (stack: back() is next reused).
};

} // namespace types

#endif // ATOMIC_VECTOR_HPP
