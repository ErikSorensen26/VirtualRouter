/**
 * @file LsdbTable.h
 * @brief OSPF LSDB table: aggregated LSA storage and multi-index access per area.
 * @ingroup OSPF_DATABASE
 */

#ifndef OSPF_LSDB_TABLE_H
#define OSPF_LSDB_TABLE_H

#include <utility>
#include <RCU.hpp>
#include "LsdbTypes.hpp"

namespace routing::ospf
{

/**
 * @brief Unified LSDB container that maintains multiple synchronized indexes over `LsaRecord` objects.
 * @ingroup OSPF_DATABASE
 *
 * `LsdbTable` is the single authoritative store for all LSAs within one OSPF
 * area or AS-scope.  It owns the `LsaRecord` objects (via `O_LSDB`, the
 * ordered primary map) and maintains three additional pointer-based indexes:
 * - `U_LSDB` — unordered index for O(1) key lookups.
 * - `A_LSDB` — per-advertiser index for iterating all LSAs from one router.
 * - `T_LSDB` — per-type index for iterating all LSAs of a given type.
 *
 * All four structures are kept in sync on every insert, update, and erase.
 * The three pointer indexes never own the records; they point into `O_LSDB`.
 *
 * ## Architectural Role
 * `LsdbTable` sits between the flood manager (which calls `upsertMeta` /
 * `upsertBody` when a new or updated LSA arrives) and the SPF engine (which
 * iterates via `forEachInType` and `forEachInAdv`).  It does not perform
 * flooding decisions or SPF computation; those responsibilities belong to
 * `FloodManager` and `SpfEngine` respectively.
 *
 * ## Lifecycle & Ownership
 * Created and owned by the OSPF `Area`.  Move and copy are deleted because
 * the pointer indexes would be invalidated by a container relocation. A record erased while something may still
 * read it is not freed in place; see @ref retireStorage.
 *
 * ## Concurrency Model
 * All public methods must be called from the area's single-threaded
 * `ProcessQueue`.  There is no internal locking; the OSPF scheduler enforces
 * the single-writer invariant.  The one exception is @ref forEachShown, which a
 * show calls from its own thread: records are retired through RCU rather than
 * freed in place and installed headers are written with @ref storeHeader /
 * @ref storeAge, but the `U_LSDB` index it walks is not synchronized with the writer.
 *
 * @warning Move construction and assignment are deleted.  Do not attempt to
 * move an `LsdbTable` after construction; pointer indexes would be dangling.
 *
 * @see LsaRecord
 * @see FloodManager
 */
class LsdbTable final
{
public:

    /**
     * @brief Constructs an empty LSDB table.
     */
    explicit LsdbTable() : db() {}

    // Not movable: the secondary indexes hold pointers into dbStorage.
    LsdbTable(LsdbTable&&) noexcept = delete;
    LsdbTable& operator=(LsdbTable&&) noexcept = delete;

    // CAPACITY

    /**
     * @brief Pre-allocates bucket capacity in the primary unordered index.
     * @param n Number of entries to reserve capacity for.
     */
    void reserve(size_t n);
    size_t size() const noexcept;
    bool empty() const noexcept;

    // LOOKUP

    bool contains(const LsaKey& key) const;
    LsaRecord* find(const LsaKey& key);
    const LsaRecord* find(const LsaKey& key) const;

    // MUTATION

    /**
     * @brief Clears all records and indexes during area teardown.
     *
     * Currently equivalent to `clear()`; kept as a separate entry point so a
     * bulk-release allocation strategy can be reintroduced behind it without
     * touching callers.
     */
    void releaseMemory();

    /**
     * @brief Removes the record for the given key from all indexes.
     *
     * Safe to call while `LsaRecordRef` holders are outstanding: the index
     * entries are removed immediately, but the owning `dbStorage` node is
     * only freed once its `refCnt` reaches zero (see @ref retireStorage).
     *
     * @param key Full LSA key to remove.
     * @return True if the key was present and removed, false if not found.
     */
    bool erase(const LsaKey& key);

    /// Removes all records and indexes; deferred-frees any record with outstanding `LsaRecordRef` holders (see @ref retireStorage).
    void clear();

    /**
     * @brief Removes all records satisfying a predicate and returns the count erased.
     *
     * Iterates the primary store and erases every entry for which
     * `pred(key, record)` returns true.
     *
     * @tparam Pred Callable with signature `bool(const LsaKey&, LsaRecord&)`.
     * @param pred  Predicate invoked for each record.
     * @return Number of records removed.
     */
    template <typename Pred>
    size_t purgeIf(Pred&& pred);

    /**
     * @brief Inserts or updates the header metadata for an LSA, keeping all indexes in sync.
     *
     * If the key is new, a fresh `LsaRecord` is inserted into the primary store
     * and all pointer indexes are updated.  If the key already exists, the
     * stored `LsaHeader` and `flags` are updated in place.
     *
     * @param lsa   Context carrying the key, header, and provenance of the incoming LSA.
     * @param flags Record-level flags to store (e.g. SELF_ORIGINATED, CHECKSUM_VALID).
     * @return Reference to the (possibly newly created) `LsaRecord`.
     */
    LsaRecord& upsertMeta(const IncomingLsaContext& lsa, LsaRecordFlags flags);

    /**
     * @brief Calls `upsertMeta` for the header, then replaces the record's body with a default-constructed `Body`.
     *
     * @tparam Body  Decoded LSA body type; must be one of the alternatives in `LsaBody`.
     * @param lsa    Context carrying the key, header, and provenance.
     * @param flags  Record flags to store.
     * @return Reference to the newly emplaced `Body` within the record.
     */
    template <typename Body>
    Body& upsertBody(const IncomingLsaContext& lsa, LsaRecordFlags flags);

    // CONVENIENCE

    /**
     * @brief Updates `lastRefreshTime` for a self-originated LSA after a periodic refresh.
     *
     * @param key Key of the LSA to touch.
     * @return True if the key was found and updated.
     */
    bool touchRefresh(const LsaKey& key);

    /**
     * @brief Replaces the flags of an existing record without touching its header or body.
     *
     * @param key   Key of the record to modify.
     * @param flags Flags to store.
     * @return True if the key was found and updated.
     */
    bool setFlags(const LsaKey& key, LsaRecordFlags flags);

    // ITERATION

    /**
     * @brief Invokes `fn` for every valid record in the LSDB.
     *
     * @tparam Fn Callable with signature `void(const LsaKey&, LsaRecord&)`.
     * @param fn Callable invoked once per record.
     */
    template <typename Fn>
    void forEach(Fn&& fn) const;

    /**
     * @brief Invokes `fn` for every installed record; the only method a show may call.
     *
     * The caller must hold a `utils::RCU::Guard` for as long as it keeps a record reference, and must read headers
     * through @ref loadHeader. The index itself is not safe to walk while the writer inserts or erases.
     *
     * @tparam Fn Callable with signature `void(const LsaKey&, const LsaRecord&)`.
     * @param fn  Callable invoked once per installed record.
     */
    template <typename Fn>
    void forEachShown(Fn&& fn) const;

    /**
     * @brief Invokes `fn` for every record with the given advertiser key (type + advertising router).
     *
     * Uses the `A_LSDB` secondary index for O(degree) iteration without
     * scanning the full database.
     *
     * @tparam Fn  Callable with signature `void(uint32_t linkStateId, LsaRecord&)`.
     * @param key  Partial key identifying the advertising router and LSA type.
     * @param fn Callable invoked once per matching record.
     */
    template <typename Fn>
    void forEachInAdv(const LsaAdvKey& key, Fn&& fn) const;

    /**
     * @brief Invokes `fn` for every record of the specified LSA type.
     *
     * Uses the `T_LSDB` type index for O(count of type) iteration.
     *
     * @tparam Fn   Callable with signature `void(const LsaKey&, LsaRecord&)`.
     * @param type  LSA type constant (e.g. `OSPFV2_LSA_ROUTER`).
     * @param fn Callable invoked once per matching record.
     */
    template <typename Fn>
    void forEachInType(uint32_t type, Fn&& fn) const;

    /**
     * @brief Returns the number of installed records of a given LSA type.
     *
     * @param type LSA type constant.
     * @return The number of records indexed under @p type.
     */
    size_t getTypeSize(uint32_t type);

    // AGING

    /**
     * @brief Advances record ages by `deltaAge` seconds, clamping at `maxAge`; a record with the DoNotAge bit (0x8000) set is skipped.
     *
     * @param deltaAge    Seconds to add to each record's stored age.
     * @param maxAge      Age ceiling; records saturate here rather than wrapping.
     * @param eraseExpired If true, records that reach `maxAge` are removed immediately.
     * @return Number of aged records now at `maxAge`, including any that already were.
     */
    size_t ageAll(uint16_t deltaAge, uint16_t maxAge, bool eraseExpired);

    /**
     * @brief Removes all records whose stored age is at least `maxAge`.
     *
     * Called separately from `ageAll` when deferred expiry is preferred.
     *
     * @param maxAge Age threshold; records at or above this value are purged.
     * @return Number of records removed.
     */
    size_t purgeExpired(uint16_t maxAge);

    /**
     * @brief Checks whether every record in the table has the demand-circuits option set (RFC 1793).
     *
     * @return False if any record lacks it.
     */
    bool runDCIntegrityScan();

    O_LSDB& getIterableLSDB() { return dbStorage; }
    const O_LSDB& getIterableLSDB() const { return dbStorage; }
    T_LSDB& getIterableTypeLSDB() { return typeDb; }
    const T_LSDB& getIterableTypeLSDB() const { return typeDb; }

private:

    U_LSDB db;          ///< Unordered primary index for O(1) key lookups; points into dbStorage.
    T_LSDB typeDb;      ///< Type-keyed secondary index; points into dbStorage.
    A_LSDB advDb;       ///< Advertiser-keyed secondary index; points into dbStorage.
    O_LSDB dbStorage;   ///< Ordered primary store; owns all LsaRecord objects.

    std::vector<O_LSDB::node_type> pendingRemoval; ///< Extracted `dbStorage` nodes awaiting `refCnt == 0` before being freed by @ref reapPending.

private:
    /// Removes @p key from `db`, `advDb` and `typeDb`; `dbStorage` is left to @ref retireStorage.
    void unindex(const LsaKey& key);

    /**
     * @brief Removes @p key's node from `dbStorage`, retiring it through RCU if
     * unreferenced or moving it to @ref pendingRemoval otherwise.
     *
     * Keeps outstanding `LsaRecordRef` holders valid across an index-level
     * erase instead of leaving them dangling, and a show still reading the
     * record under its RCU guard keeps it alive.
     *
     * @param key Key of the record to remove.
     */
    void retireStorage(const LsaKey& key);

    /// @brief Same as @ref retireStorage for the node at @p it. @return The node after it.
    O_LSDB::iterator retireAt(O_LSDB::iterator it);

    /// @brief Hands extracted node @p node to RCU, which frees it once no show can still be reading it.
    static void retireNode(O_LSDB::node_type&& node);

    /// Retires any @ref pendingRemoval node whose `refCnt` has since dropped to zero.
    void reapPending();

    /**
     * @brief Emplaces a default-constructed `Body` into the record's variant.
     *
     * @tparam Body LSA body type to emplace.
     * @param rec   Record into which the body is emplaced.
     * @return Reference to the newly constructed body.
     */
    template <typename Body>
    Body& emplaceBody(LsaRecord& rec);

    /**
     * @brief Adds two ages with saturation at `maxAge`, avoiding uint16_t overflow.
     *
     * @param a      Current age.
     * @param b      Delta to add.
     * @param maxAge Ceiling value; result is clamped here.
     * @return `min(a + b, maxAge)`.
     */
    static inline uint16_t saturatingAddAge(uint16_t a, uint16_t b, uint16_t maxAge) noexcept
    {
        const uint32_t sum = static_cast<uint32_t>(a) + static_cast<uint32_t>(b);
        return static_cast<uint16_t>(sum >= maxAge ? maxAge : sum);
    }
};

template <typename Body>
inline Body& LsdbTable::upsertBody(const IncomingLsaContext& ctx, LsaRecordFlags flags)
{
    LsaRecord& rec = upsertMeta(ctx, flags);
    return emplaceBody<Body>(rec);
}

template <typename Body>
inline Body& LsdbTable::emplaceBody(LsaRecord& rec)
{
    return rec.body.template emplace<Body>();
}

template <typename Fn>
inline void LsdbTable::forEach(Fn&& fn) const
{
    // The owning store, not the pointer index: fn may erase.
    for (auto& kv : dbStorage)
        fn(kv.first, const_cast<LsaRecord&>(kv.second));
}

template <typename Fn>
inline void LsdbTable::forEachShown(Fn&& fn) const
{
    for (const auto& [key, rec] : db)
        if (rec)
            fn(key, *rec);
}

template <typename Fn>
inline void LsdbTable::forEachInAdv(const LsaAdvKey& advRtr, Fn&& fn) const
{
    auto it = advDb.find(advRtr);
    if (it == advDb.end()) return;
    for (auto& kv : it->second)
        if (kv.second)
            fn(kv.first, *kv.second);
}

template <typename Fn>
inline void LsdbTable::forEachInType(uint32_t type, Fn&& fn) const
{
    auto it = typeDb.find(type);
    if (it == typeDb.end()) return;
    for (const auto& kv : it->second)
        if (kv.second)
            fn(kv.first, *kv.second);
}

template <typename Pred>
inline size_t LsdbTable::purgeIf(Pred&& pred)
{
    size_t removed = 0;
    for (auto it = dbStorage.begin(); it != dbStorage.end();)
    {
        if (pred(it->first, it->second))
        {
            unindex(it->first);
            it = retireAt(it);
            ++removed;
        }
        else
        {
            ++it;
        }
    }
    reapPending();
    return removed;
}
} // namespace routing::ospf

#endif // OSPF_LSDB_TABLE_H
