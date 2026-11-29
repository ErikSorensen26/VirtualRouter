/**
 * @file FlatMap.hpp
 * @brief Unordered map with boost::unordered_flat_map-style group probing; reference-stable elements by default.
 * @ingroup TYPES
 */

#ifndef TYPES_FLAT_MAP_HPP
#define TYPES_FLAT_MAP_HPP

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include "FlatHashTable.hpp"

namespace types
{

/**
 * @brief Single-threaded unordered map: open addressing over 15-slot groups, SIMD metadata probing, reference-stable values.
 * @ingroup TYPES
 *
 * The layout and probe algorithm follow boost::unordered_flat_map: each group of 15 element slots carries a 16-byte
 * metadata word, and one 128-bit SSE2 compare tells which slots can match a hash. A lookup compares keys only for
 * slots whose 8-bit reduced hash matches, and stops at the first group the hash never overflowed. There are no
 * tombstones, so erase leaves the slot available. Maximum load is 0.875.
 *
 * Elements live in fixed blocks by default, so a pointer or reference to an element stays valid until that element is
 * erased or the map is cleared: growth and rehash move only the control bytes, never the elements. This also means the
 * mapped type need not be movable. Pass @ref FlatInlineStorage as @p StoragePolicy (or use @ref FastFlatMap) for the
 * fastest layout, where elements sit in their slots and every pointer or reference is invalidated by insert, erase
 * and rehash.
 *
 * This container is not thread-safe and does no lock-free publication; every operation must be serialized by the
 * caller. For a one-writer/many-reader map with RCU reclamation, use `types::lockfree::UnorderedMap` instead.
 *
 * @tparam Key           Key type.
 * @tparam T             Mapped type.
 * @tparam Hash          Hash functor, `size_t(const Key&)`; its result is mixed, so a weak hash such as `std::hash<int>` is fine.
 * @tparam KeyEqual      Equality functor, `bool(const Key&, const Key&)`.
 * @tparam StoragePolicy Element storage, @ref FlatStableStorage (default) or @ref FlatInlineStorage.
 */
template<
    typename Key,
    typename T,
    typename Hash     = std::hash<Key>,
    typename KeyEqual = std::equal_to<Key>,
    template<typename> class StoragePolicy = FlatStableStorage
>
class FlatMap
{
    using Table = detail::FlatTable<std::pair<const Key, T>, Key, detail::FlatPairKey, Hash, KeyEqual, StoragePolicy>;

public:
    using key_type        = Key;
    using mapped_type     = T;
    using value_type      = std::pair<const Key, T>;
    using size_type       = std::size_t;
    using difference_type = std::ptrdiff_t;
    using hasher          = Hash;
    using key_equal       = KeyEqual;
    using reference       = value_type&;
    using const_reference = const value_type&;
    using pointer         = value_type*;
    using const_pointer   = const value_type*;
    using iterator        = typename Table::template basic_iterator<false>;
    using const_iterator  = typename Table::template basic_iterator<true>;

    /// @brief Creates an empty map.
    FlatMap() = default;

    /**
     * @brief Creates an empty map with room for @p initialCapacity elements.
     * @param initialCapacity Element count to reserve.
     */
    explicit FlatMap(size_type initialCapacity) { reserve(initialCapacity); }

    /**
     * @brief Creates an empty map with room and the given functors.
     * @param initialCapacity Element count to reserve.
     * @param hash            Hash functor.
     * @param equal           Equality functor.
     */
    FlatMap(size_type initialCapacity, const Hash& hash, const KeyEqual& equal)
        : table(hash, equal)
    {
        reserve(initialCapacity);
    }

    /**
     * @brief Creates a map from @p init.
     * @param init Elements to insert.
     */
    FlatMap(std::initializer_list<value_type> init)
    {
        reserve(init.size());
        for (const value_type& value : init)
            insert(value);
    }

    /**
     * @brief Creates a map from @p init with the given functors.
     * @param init  Elements to insert.
     * @param hash  Hash functor.
     * @param equal Equality functor.
     */
    FlatMap(std::initializer_list<value_type> init, const Hash& hash, const KeyEqual& equal)
        : table(hash, equal)
    {
        reserve(init.size());
        for (const value_type& value : init)
            insert(value);
    }

    /// @brief Copies every element of @p other.
    FlatMap(const FlatMap& other)
    {
        reserve(other.size());
        for (const value_type& value : other)
            insert(value);
    }

    FlatMap(FlatMap&& other) noexcept = default;

    /// @brief Replaces the contents with a copy of @p other.
    FlatMap& operator=(const FlatMap& other)
    {
        if (this != &other)
        {
            FlatMap copy(other);
            swap(copy);
        }
        return *this;
    }

    FlatMap& operator=(FlatMap&& other) noexcept = default;

    /// @brief Replaces the contents with @p init.
    FlatMap& operator=(std::initializer_list<value_type> init)
    {
        clear();
        reserve(init.size());
        for (const value_type& value : init)
            insert(value);
        return *this;
    }

    /// @brief Inserts @p value when its key is absent.
    std::pair<iterator, bool> insert(const value_type& value)
    {
        auto [loc, inserted] = table.insertKeyed(value.first, [&](auto& slot) { table.construct(slot, value); });
        return {table.template iteratorAt<false>(loc), inserted};
    }

    /// @brief Inserts @p value when its key is absent.
    std::pair<iterator, bool> insert(value_type&& value)
    {
        auto [loc, inserted] = table.insertKeyed(value.first, [&](auto& slot) { table.construct(slot, std::move(value)); });
        return {table.template iteratorAt<false>(loc), inserted};
    }

    /**
     * @brief Constructs a value from @p args and inserts it when its key is absent.
     *
     * The value is built before the lookup, so the key must be derivable from @p args alone; use @ref tryEmplace when
     * the construction should be skipped for an existing key.
     *
     * @param args Arguments for the value's constructor.
     * @return The iterator and true when inserted; the existing element's iterator and false otherwise.
     */
    template<typename... Args>
    std::pair<iterator, bool> emplace(Args&&... args)
    {
        value_type value(std::forward<Args>(args)...);
        return insert(std::move(value));
    }

    /**
     * @brief Inserts @p key with a value built in place from @p args when the key is absent.
     * @param key  Key to insert.
     * @param args Arguments for the mapped value's constructor; unused when the key is present.
     * @return The iterator and true when inserted; the existing element's iterator and false otherwise.
     */
    template<typename... Args>
    std::pair<iterator, bool> tryEmplace(const Key& key, Args&&... args)
    {
        auto [loc, inserted] = table.insertKeyed(key, [&](auto& slot) {
            table.construct(slot, std::piecewise_construct, std::forward_as_tuple(key),
                            std::forward_as_tuple(std::forward<Args>(args)...));
        });
        return {table.template iteratorAt<false>(loc), inserted};
    }

    /**
     * @brief Inserts @p key with @p value, or assigns @p value to the existing element.
     * @param key   Key to insert or assign.
     * @param value Mapped value to insert or assign.
     * @return The iterator and true when inserted; the existing element's iterator and false otherwise.
     */
    template<typename M>
    std::pair<iterator, bool> insertOrAssign(const Key& key, M&& value)
    {
        const auto found = table.findLocator(key, table.hashOf(key));
        if (found.found())
        {
            table.valueAt(found).second = std::forward<M>(value);
            return {table.template iteratorAt<false>(found), false};
        }
        return tryEmplace(key, std::forward<M>(value));
    }

    /**
     * @brief Looks up @p key.
     * @param key Key to find.
     * @return Iterator to the element, or @ref end.
     */
    iterator find(const Key& key)
    {
        const auto loc = table.findLocator(key, table.hashOf(key));
        return loc.found() ? table.template iteratorAt<false>(loc) : end();
    }

    /**
     * @brief Looks up @p key.
     * @param key Key to find.
     * @return Iterator to the element, or @ref end.
     */
    const_iterator find(const Key& key) const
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
     * @brief Counts the elements with key @p key.
     * @param key Key to look up.
     * @return 1 if present, 0 otherwise.
     */
    size_type count(const Key& key) const { return contains(key) ? 1 : 0; }

    /**
     * @brief Returns the mapped value of @p key, inserting a default-constructed one when absent.
     * @param key Key to look up.
     * @return Reference to the mapped value.
     */
    T& operator[](const Key& key) { return tryEmplace(key).first->second; }

    /**
     * @brief Returns the mapped value of @p key.
     * @param key Key to look up.
     * @return Reference to the mapped value.
     * @throws std::out_of_range When the key is absent.
     */
    T& at(const Key& key)
    {
        const auto loc = table.findLocator(key, table.hashOf(key));
        if (!loc.found())
            throw std::out_of_range("FlatMap::at: key not found");
        return table.valueAt(loc).second;
    }

    /**
     * @brief Returns the mapped value of @p key.
     * @param key Key to look up.
     * @return Reference to the mapped value.
     * @throws std::out_of_range When the key is absent.
     */
    const T& at(const Key& key) const
    {
        const auto loc = table.findLocator(key, table.hashOf(key));
        if (!loc.found())
            throw std::out_of_range("FlatMap::at: key not found");
        return table.valueAt(loc).second;
    }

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
    iterator begin() noexcept { return table.begin(); }

    /// @brief End marker.
    iterator end() noexcept { return table.end(); }

    /// @brief Iterator to the first element.
    const_iterator begin() const noexcept { return table.begin(); }

    /// @brief End marker.
    const_iterator end() const noexcept { return table.end(); }

    /// @brief Iterator to the first element.
    const_iterator cbegin() const noexcept { return table.begin(); }

    /// @brief End marker.
    const_iterator cend() const noexcept { return table.end(); }

    /// @brief Exchanges the contents of two maps.
    void swap(FlatMap& other) noexcept { table.swap(other.table); }

private:
    Table table;
};

/// @brief @ref FlatMap with elements stored inline in their slots: the fastest layout, with references invalidated by growth.
template<typename Key, typename T, typename Hash = std::hash<Key>, typename KeyEqual = std::equal_to<Key>>
using FastFlatMap = FlatMap<Key, T, Hash, KeyEqual, FlatInlineStorage>;

/// @brief Same as @ref FlatMap: element references stay valid until the element is erased.
template<typename Key, typename T, typename Hash = std::hash<Key>, typename KeyEqual = std::equal_to<Key>>
using StableFlatMap = FlatMap<Key, T, Hash, KeyEqual, FlatStableStorage>;

} // namespace types

#endif // TYPES_FLAT_MAP_HPP
