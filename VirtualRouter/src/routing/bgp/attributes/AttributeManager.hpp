/**
 * @file AttributeManager.hpp
 * @brief Ref-counted flyweight interning store for BGP path attributes and paths.
 */

/**
 * @defgroup BGP_ATTRIBUTES BGP Attributes
 * @ingroup BGP
 * @brief Path attribute storage, reference counting, and attribute type definitions.
 */

#ifndef BGP_ATTRIBUTE_MANAGER_HPP
#define BGP_ATTRIBUTE_MANAGER_HPP

#include <unordered_map>
#include <cstdint>
#include <deque>
#include <vector>
#include <cassert>

#include "AttributeTypes.hpp"

namespace routing::bgp
{
/**
 * @brief Interns and ref-counts BGP @ref Attributes and @ref Path pairs, deduplicating
 *        identical attribute sets across routes.
 * @ingroup BGP_ATTRIBUTES
 *
 * Two-level flyweight. Distinct @ref Attributes values are stored once in @c idToAttr and keyed by value in
 * @c attrToId; distinct (attrId, Path) pairs are stored once in @c idToPath and keyed in @c pathToId. A route holds one
 * @c uint32_t path ID instead of a copy of the attribute set, so routes that differ only in, say, next hop share the
 * attributes.
 *
 * Invariants:
 * - Every live path entry holds exactly one reference on its attribute entry, so an attribute entry's ref count is the
 *   number of live paths sharing it.
 * - acquire() hands back exactly one reference; each successful retain() adds one and each release() drops one. A caller
 *   must release every reference it holds exactly once: a double release corrupts the count and lets the entry be
 *   handed out again while it is still in use.
 * - A path ID is valid until its last reference is released; after that the slot number is recycled for a new entry.
 * - The getters assert on IDs that are out of range or released; retain() and release() quietly ignore them.
 * - clear() drops everything regardless of outstanding references, leaving every ID held by a caller stale.
 *
 * TODO: Not thread-safe: the manager does no locking, so callers facing more than one thread must serialize access.
 */
class AttributeManager
{
public:
    /**
     * @brief Interns @p attrs and @p path, returning the path ID with one reference (refcount starts at 1).
     *
     * Reuses the existing attribute and path entries when identical ones are already stored, incrementing their ref
     * counts; otherwise creates them. An existing path entry already holds the reference its attribute entry needs, so
     * only a newly created path increments the attribute ref count.
     * @param attrs The path attributes, stored once and shared by every path with the same attribute set.
     * @param path The path fields that tell routes with identical attributes apart.
     * @return The path ID, holding one reference that the caller must release().
     */
    uint32_t acquire(const Attributes& attrs, const Path& path)
    {
        uint32_t attrId = 0;
        auto ait = attrToId.find(attrs);
        if (ait != attrToId.end())
        {
            attrId = ait->second;
        }
        else
        {
            if (!freeAttrIds.empty())
            {
                attrId = freeAttrIds.back();
                freeAttrIds.pop_back();
            }
            else
            {
                attrId = static_cast<uint32_t>(idToAttr.size());
                idToAttr.emplace_back();
            }

            AttrEntry& attrEntry = idToAttr[attrId];
            attrEntry.attrs = attrs;
            attrEntry.refCount = 0;
            attrEntry.used = true;

            attrToId.emplace(attrEntry.attrs, attrId);
        }

        PathKey key{attrId, path};
        auto pit = pathToId.find(key);
        if (pit != pathToId.end())
        {
            const uint32_t pathId = pit->second;
            ++idToPath[pathId].refCount;
            return pathId;
        }

        AttrEntry& attrEntry = idToAttr[attrId];
        ++attrEntry.refCount;

        uint32_t pathId = 0;
        if (!freePathIds.empty())
        {
            pathId = freePathIds.back();
            freePathIds.pop_back();
        }
        else
        {
            pathId = static_cast<uint32_t>(idToPath.size());
            idToPath.emplace_back();
        }

        PathEntry& pathEntry = idToPath[pathId];
        pathEntry.path = path;
        pathEntry.attrId = attrId;
        pathEntry.refCount = 1;
        pathEntry.used = true;

        pathToId.emplace(key, pathId);

        return pathId;
    }

    /**
     * @brief Adds one reference to @p id.
     * @param id The path ID to hold; out-of-range and released IDs are ignored.
     * @return True when the reference was taken, false when the ID was out of range or not in use.
     */
    bool retain(uint32_t id)
    {
        if (id >= idToPath.size())
            return false;

        PathEntry& entry = idToPath[id];
        if (!entry.used)
            return false;

        ++entry.refCount;
        return true;
    }

    /**
     * @brief Drops one reference to @p id, freeing the path entry at zero (and its attribute entry, if it was the
     *        attribute's last user).
     *
     * Out-of-range IDs, released IDs and entries already at zero are ignored silently: a stray release cannot report
     * itself, so the only symptom is a reference count that drifts.
     * @param id The path ID whose reference is dropped.
     */
    void release(uint32_t id)
    {
        if (id >= idToPath.size())
            return;

        PathEntry& entry = idToPath[id];

        if (!entry.used)
            return;

        if (entry.refCount == 0)
            return;

        if (--entry.refCount > 0)
            return;

        PathKey key{entry.attrId, entry.path};

        pathToId.erase(key);

        releaseAttr(entry.attrId);

        entry.used = false;
        freePathIds.push_back(id);
    }

    /**
     * @brief The interned attributes behind @p id.
     * @param id A path ID currently in use; an out-of-range or released ID asserts.
     * @return The shared attribute set, valid only while a reference to @p id is held.
     */
    const Attributes& getAttributes(uint32_t id) const
    {
        assert(id < idToPath.size());
        const PathEntry& pathEntry = idToPath[id];
        assert(pathEntry.used);
        assert(pathEntry.attrId < idToAttr.size());
        return idToAttr[pathEntry.attrId].attrs;
    }

    /**
     * @brief The interned path behind @p id.
     * @param id A path ID currently in use; an out-of-range or released ID asserts.
     * @return The stored path fields, valid only while a reference to @p id is held.
     */
    const Path& getPath(uint32_t id) const
    {
        assert(id < idToPath.size());
        const PathEntry& pathEntry = idToPath[id];
        assert(pathEntry.used);
        return pathEntry.path;
    }

    /**
     * @brief A copy of both the interned attributes and path behind @p id.
     * @param id A path ID currently in use; an out-of-range or released ID asserts.
     * @return The attributes and path by value, so the copy stays valid after @p id is released.
     */
    PathAttribute get(uint32_t id) const
    {
        assert(id < idToPath.size());
        const PathEntry& pathEntry = idToPath[id];
        assert(pathEntry.used);
        assert(pathEntry.attrId < idToAttr.size());
        return PathAttribute{ idToAttr[pathEntry.attrId].attrs, pathEntry.path };
    }

    /// @brief Drops every interned attribute and path, ignoring ref counts and leaving every outstanding ID stale.
    void clear()
    {
        attrToId.clear();
        idToAttr.clear();
        freeAttrIds.clear();

        pathToId.clear();
        idToPath.clear();
        freePathIds.clear();
    }

    /**
     * @brief Pre-reserves room for @p n attribute and path entries.
     *
     * Only the two entry vectors are reserved; the lookup maps still grow on demand. An estimate is enough, since IDs
     * recycled from the free lists reuse the reserved slots.
     * @param n Expected number of live entries of each kind.
     */
    void reserve(size_t n)
    {
        idToAttr.reserve(n);
        idToPath.reserve(n);
    }

private:

    /**
     * @brief Drops one reference to attribute entry @p id, freeing it for reuse at zero.
     *
     * Called only from release() once the path holding the reference is gone, so the count must still be positive.
     * @param id The attribute ID whose reference is dropped.
     */
    void releaseAttr(uint32_t id)
    {
        if (id >= idToAttr.size())
            return;

        AttrEntry& entry = idToAttr[id];

        if (!entry.used)
            return;

        if (entry.refCount == 0)
            return;

        if (--entry.refCount > 0)
            return;

        attrToId.erase(entry.attrs);

        entry.used = false;
        freeAttrIds.push_back(id);
    }
private:

    /// @brief One interned attribute set and how many live paths share it.
    struct AttrEntry
    {
        Attributes attrs{};             ///< The interned value; the map key is a copy of it.
        uint32_t refCount = 0;          ///< Number of live path entries naming this attribute entry.
        bool used = false;              ///< False once freed; the slot stays in the vector for reuse.
    };

    /// @brief One interned (attribute set, path) pair and how many holders reference it.
    struct PathEntry
    {
        Path path{};                    ///< The path fields stored with the shared attributes.
        uint32_t attrId = 0;            ///< Index into @c idToAttr of the shared attribute set.
        uint32_t refCount = 0;          ///< Number of references handed out and not yet released.
        bool used = false;              ///< False once freed; the slot stays in the vector for reuse.
    };

    /// @brief The value the path map is keyed on: an attribute ID plus the path fields.
    struct PathKey
    {
        uint32_t attrId;
        Path path;

        bool operator==(const PathKey& o) const noexcept = default;
    };

    /// @brief Hashes a @c PathKey, combining the attribute ID with the path fields' own hash.
    struct PathKeyHash
    {
        size_t operator()(const PathKey& k) const noexcept
        {
            size_t h = std::hash<uint32_t>{}(k.attrId);
            h ^= std::hash<Path>{}(k.path) + 0x9e3779b9 + (h << 6) + (h >> 2);
            return h;
        }
    };

    std::unordered_map<Attributes, uint32_t> attrToId;   ///< Interned attribute set to its slot in @c idToAttr.
    std::vector<AttrEntry> idToAttr;                     ///< Attribute slots, never shrunk; @c used marks the live ones.
    std::deque<uint32_t> freeAttrIds;                    ///< Slots freed by releaseAttr(), reused newest first.

    std::unordered_map<PathKey, uint32_t, PathKeyHash> pathToId; ///< Live (attribute, path) pairs to their slot.
    std::vector<PathEntry> idToPath;                     ///< Path slots, never shrunk; @c used marks the live ones.
    std::deque<uint32_t> freePathIds;                    ///< Slots freed by release(), reused newest first.
};
} // namespace routing::bgp

#endif // BGP_ATTRIBUTE_MANAGER_HPP

