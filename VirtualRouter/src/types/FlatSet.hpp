/**
 * @file FlatSet.hpp
 * @brief Unordered set with boost::unordered_flat_set-style group probing; reference-stable elements by default.
 * @ingroup TYPES
 */

#ifndef TYPES_FLAT_SET_HPP
#define TYPES_FLAT_SET_HPP

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <type_traits>
#include <utility>
#include "FlatHashTable.hpp"

namespace types
{

/**
 * @brief Single-threaded unordered set: open addressing over 15-slot groups, SIMD metadata probing, reference-stable keys.
 * @ingroup TYPES
 *
 * The set half of @ref FlatMap; it uses the same table. Elements live in fixed blocks by default, so a pointer or
 * reference to an element stays valid until that element is erased or the set is cleared: growth and rehash move only
 * the control bytes. Pass @ref FlatInlineStorage as @p StoragePolicy (or use @ref FastFlatSet) for the fastest layout,
 * where elements sit in their slots and every pointer or reference is invalidated by insert, erase and rehash.
 *
 * This container is not thread-safe; every operation must be serialized by the caller.
 *
 * @tparam Key           Key type.
 * @tparam Hash          Hash functor, `size_t(const Key&)`; its result is mixed, so a weak hash is fine.
 * @tparam KeyEqual      Equality functor, `bool(const Key&, const Key&)`.
 * @tparam StoragePolicy Element storage, @ref FlatStableStorage (default) or @ref FlatInlineStorage.
 */
template<
    typename Key,
    typename Hash     = std::hash<Key>,
    typename KeyEqual = std::equal_to<Key>,
    template<typename> class StoragePolicy = FlatStableStorage
>
class FlatSet
{
    using Table = detail::FlatTable<Key, Key, detail::FlatSelfKey, Hash, KeyEqual, StoragePolicy>;

public:
    using key_type        = Key;
    using value_type      = Key;
    using size_type       = std::size_t;
    using difference_type = std::ptrdiff_t;
    using hasher          = Hash;
    using key_equal       = KeyEqual;
    using reference       = const Key&;
    using const_reference = const Key&;
    using pointer         = const Key*;
    using const_pointer   = const Key*;
    using iterator        = typename Table::template basic_iterator<true>;
    using const_iterator  = iterator;

    /// @brief Creates an empty set.
    FlatSet() = default;

    /**
     * @brief Creates an empty set with room for @p initialCapacity elements.
     * @param initialCapacity Element count to reserve.
     */
    explicit FlatSet(size_type initialCapacity) { reserve(initialCapacity); }

    /**
     * @brief Creates an empty set with room and the given functors.
     * @param initialCapacity Element count to reserve.
     * @param hash            Hash functor.
     * @param equal           Equality functor.
     */
    FlatSet(size_type initialCapacity, const Hash& hash, const KeyEqual& equal)
        : table(hash, equal)
    {
        reserve(initialCapacity);
    }

    /**
     * @brief Creates a set from @p init.
     * @param init Elements to insert.
     */
    FlatSet(std::initializer_list<Key> init)
    {
        reserve(init.size());
        for (const Key& value : init)
            insert(value);
    }

    /// @brief Copies every element of @p other.
    FlatSet(const FlatSet& other)
    {
        reserve(other.size());
        for (const Key& value : other)
            insert(value);
    }

    FlatSet(FlatSet&& other) noexcept = default;

    /// @brief Replaces the contents with a copy of @p other.
    FlatSet& operator=(const FlatSet& other)
    {
        if (this != &other)
        {
            FlatSet copy(other);
            swap(copy);
        }
        return *this;
    }

    FlatSet& operator=(FlatSet&& other) noexcept = default;

    /// @brief Replaces the contents with @p init.
    FlatSet& operator=(std::initializer_list<Key> init)
    {
        clear();
        reserve(init.size());
        for (const Key& value : init)
            insert(value);
        return *this;
    }

    /// @brief Inserts @p value when it is absent.
    std::pair<iterator, bool> insert(const Key& value)
    {
        auto [loc, inserted] = table.insertKeyed(value, [&](auto& slot) { table.construct(slot, value); });
        return {table.template iteratorAt<true>(loc), inserted};
    }

    /// @brief Inserts @p value when it is absent.
    std::pair<iterator, bool> insert(Key&& value)
    {
        auto [loc, inserted] = table.insertKeyed(value, [&](auto& slot) { table.construct(slot, std::move(value)); });
        return {table.template iteratorAt<true>(loc), inserted};
    }

    /**
     * @brief Constructs an element from @p args and inserts it when absent.
     *
     * The element is built before the lookup, so the key must be derivable from @p args alone.
     *
     * @param args Arguments for the element's constructor.
     * @return The iterator and true when inserted; the existing element's iterator and false otherwise.
     */
    template<typename... Args>
    std::pair<iterator, bool> emplace(Args&&... args)
    {
        Key value(std::forward<Args>(args)...);
        return insert(std::move(value));
    }

    /**
     * @brief Looks up @p key.
     * @param key Key to find.
     * @return Iterator to the element, or @ref end.
     */
    iterator find(const Key& key) const
    {
        const auto loc = table.findLocator(key, table.hashOf(key));
        return loc.found() ? table.template iteratorAt<true>(loc) : end();
    }

    /**
     * @brief Tests whether @p key is present.
     * @param key Key to look up.
     * @return True if present.
     */
    bool contains(const Key& key) const { return table.findLocator(key, table.hashOf(key)).found(); }

    /**
     * @brief Counts the elements equal to @p key.
     * @param key Key to look up.
     * @return 1 if present, 0 otherwise.
     */
    size_type count(const Key& key) const { return contains(key) ? 1 : 0; }

    /**
     * @brief Removes @p key.
     * @param key Key to remove.
     * @return Number of elements removed, 0 or 1.
     */
    size_type erase(const Key& key) { return table.eraseKey(key); }

    /**
     * @brief Removes the element @p pos points at.
     * @param pos Iterator to the element.
     * @return Iterator to the element after it.
     */
    iterator erase(iterator pos) { return table.eraseIterator(pos); }

    /// @brief Removes every element.
    void clear() { table.clear(); }

    /**
     * @brief Ensures room for @p n elements without growing.
     * @param n Wanted element count.
     */
    void reserve(size_type n) { table.reserve(n); }

    /// @brief Number of elements.
    size_type size() const noexcept { return table.size(); }

    /// @brief True when there are no elements.
    bool empty() const noexcept { return table.empty(); }

    /// @brief Element slots available without growing.
    size_type capacity() const noexcept { return table.capacity(); }

    /// @brief Elements per available slot.
    float load_factor() const noexcept
    {
        return capacity() == 0 ? 0.0f : static_cast<float>(size()) / static_cast<float>(capacity());
    }

    /// @brief The load factor the table grows at, 0.875.
    static constexpr float max_load_factor() noexcept { return 0.875f; }

    /// @brief The hash functor.
    const Hash& hash_function() const noexcept { return table.hash_function(); }

    /// @brief The equality functor.
    const KeyEqual& key_eq() const noexcept { return table.key_eq(); }

    /// @brief Iterator to the first element.
    iterator begin() noexcept { return iterator(table.begin()); }

    /// @brief End marker.
    iterator end() noexcept { return iterator(table.end()); }

    /// @brief Iterator to the first element.
    iterator begin() const noexcept { return table.begin(); }

    /// @brief End marker.
    iterator end() const noexcept { return table.end(); }

    /// @brief Iterator to the first element.
    iterator cbegin() const noexcept { return table.begin(); }

    /// @brief End marker.
    iterator cend() const noexcept { return table.end(); }

    /// @brief Exchanges the contents of two sets.
    void swap(FlatSet& other) noexcept { table.swap(other.table); }

private:
    Table table;
};

/// @brief @ref FlatSet with elements stored inline in their slots: the fastest layout, with references invalidated by growth.
template<typename Key, typename Hash = std::hash<Key>, typename KeyEqual = std::equal_to<Key>>
using FastFlatSet = FlatSet<Key, Hash, KeyEqual, FlatInlineStorage>;

/// @brief Same as @ref FlatSet: element references stay valid until the element is erased.
template<typename Key, typename Hash = std::hash<Key>, typename KeyEqual = std::equal_to<Key>>
using StableFlatSet = FlatSet<Key, Hash, KeyEqual, FlatStableStorage>;

} // namespace types

#endif // TYPES_FLAT_SET_HPP
