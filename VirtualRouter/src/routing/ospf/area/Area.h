/**
 * @file Area.h
 * @brief OSPF area object: owns the LSDB, SPF manager, flood manager, and intra-area originator for one area.
 * @ingroup OSPF_AREA
 */

/**
 * @defgroup OSPF_AREA OSPF Area
 * @ingroup OSPF
 * @brief Area object, origination context, intra-area originator, and intra-area route manager.
 */

#ifndef OSPF_AREA_H
#define OSPF_AREA_H

#include "registry/show/stats/ospf/OspfDatabaseShow.h"
#include <optional>

#include "ospf/database/LsdbTable.h"
#include "ospf/spf/SpfManager.h"
#include "ospf/FlagManager.hpp"
#include "IntraRouteManager.h"
#include "ospf/flooding/FloodManager.h"
#include "OriginatorContext.h"
#include "ospf/ospfv2/area/OpaqueOriginatorV2.h"
#include "registry/show/data/Statistic.hpp" // IWYU pragma: keep

namespace config { enum class OspfAreaType; }
namespace config { struct OspfInterfaceBaseRegistry; }
class Internal_OspfTest;
class OspfBenchmarkTest;

namespace routing::ospf
{
struct OspfPath;
struct RouteManagerUtility;
class OspfProcess;
class OspfInterfaceBase;
class InterfaceManager;
class OspfRib;
class TopologyTable;
class GracefulRestartManager;

/**
 * @brief Returns true if the LSA has reached or exceeded MaxAge.
 *
 * @param h      LSA header whose age field is tested.
 * @param maxAge Protocol-defined maximum age (see @ref OSPF_MAX_AGE).
 * @return True if the age is at least @p maxAge.
 */
constexpr inline bool isMaxAge(const LsaHeader& h, uint16_t maxAge) noexcept
{
    return h.age >= maxAge;
}

/**
 * @brief Computes the absolute difference between two unsigned 16-bit ages without wrapping.
 *
 * Used to compare LSA ages when deciding whether one instance is newer than
 * another (the MaxAgeDiff rule of RFC 2328 §13.1).
 *
 * @param a First age value.
 * @param b Second age value.
 * @return Absolute difference, saturated to uint16_t range.
 */
constexpr inline uint16_t absDiffU16(uint16_t a, uint16_t b) noexcept
{
    return (a >= b) ? static_cast<uint16_t>(a - b) : static_cast<uint16_t>(b - a);
}

/**
 * @brief Result of LSA wire-format calculations (checksum and total length).
 * @ingroup OSPF_AREA
 */
struct CalcResults
{
    uint16_t checksum; ///< Fletcher-16 checksum covering the LSA header and body.
    uint16_t size;     ///< Total wire size of the LSA in bytes (20-byte header + body).
};

/**
 * @brief Computes the Fletcher-16 checksum and wire length for a formatted LSA.
 *
 * Iterates over the header fields and delegates body serialization to
 * `lsa.appendChecksum(check)` so the computation is policy-independent.
 *
 * @tparam Policy  PolicyV2 or PolicyV3 — controls whether the OSPFv2 options
 *                 byte is included in the checksum calculation.
 * @param hdr  LSA header fields (sequence, age, etc.).
 * @param key  LSA identity (type, Link-State ID, advertising router).
 * @param body Variant body whose active alternative provides `size()` and
 *             `appendChecksum()`.
 * @return     Populated @ref CalcResults with checksum and total wire length.
 */
template<typename Policy>
CalcResults runLsaCalculations(const LsaHeader& hdr, const LsaKey& key, const LsaBody& body)
{
    CalcResults res;

    std::visit([&](auto& lsa) {
        using T = std::decay_t<decltype(lsa)>;
        if constexpr (!std::is_same_v<T, std::monostate>)
        {
            // Finalize length
            res.size = 20 + lsa.size();

            ChecksumFletcher check;

            // The wire header decides the width: OSPFv2 carries options and a one-byte type, OSPFv3 a two-byte type.
            if constexpr (std::is_same_v<Policy, PolicyV2>)
            {
                check.add(hdr.options);
                check.add(static_cast<uint8_t>(key.lsaType));
            }
            else
            {
                check.addU16(key.lsaType);
            }
            check.addU32(key.linkStateId);
            check.addU32(key.advertisingRouter);
            check.addU32(hdr.sequence);
            check.addU16(0);        // The checksum field itself, summed as zero.
            check.addU16(res.size); // Length

            lsa.appendChecksum(check);

            res.checksum = check.finalize();
        }
    }, body);

    return res;
}

/**
 * @brief Single OSPF area: owns the LSDB, SPF manager, flood engine, and LSA originator.
 * @ingroup OSPF_AREA
 *
 * An Area corresponds to the RFC 2328 §6 concept of an OSPF area.  Each area
 * holds its own link-state database (@ref LsdbTable), runs its own Dijkstra
 * computation through @ref SpfManager, and manages flooding through
 * @ref FloodManager.
 *
 * ## Architectural Role
 * Area sits below @ref OspfProcess (which owns all areas) and above individual
 * interfaces (@ref OspfInterfaceBase).  It is the unit of topology isolation in OSPF:
 * LSAs do not cross area boundaries except via ABR summary origination.
 * Constructed and destroyed by OspfProcess; construction registers an aging
 * timer, and destruction cancels all timers before the LSDB is torn down.
 *
 * ## Concurrency Model
 * All mutable Area state is accessed on the owning OspfProcess scheduler
 * thread.  `dcCompatible` is atomic because `runDCIntegrityScan()` and reads
 * of it both run on that scheduler but need an acquire/release handoff
 * around the demand-circuit-compatibility flip. `options` is also atomic by
 * the same pattern but currently has no writer in the tree -- Hello/DD
 * options actually come from @ref AreaFlagManager.
 *
 * @warning `releaseMemory()` must only be called when the LSDB is quiescent
 * (no outstanding LsaRecordRef objects held by flood or retransmission queues).
 * Releasing storage while live references exist causes undefined behavior.
 *
 * @see OspfProcess, LsdbTable, SpfManager, FloodManager, IntraOriginator, OriginatorContext
 */
class Area
{
    friend class ::Internal_OspfTest;
    friend class ::OspfBenchmarkTest; // benchmark-only: SPF-recompute-at-scale needs the same fixture access as Internal_OspfTest
public:

    /**
     * @brief Constructs an OSPF area.
     *
     * Initializes the LSDB, SPF manager, flood manager, origination context,
     * and intra-area originator, then starts the LSA aging timer.
     *
     * @param base  Owning OspfProcess.
     * @param area  32-bit area identifier (host byte order).
     */
    Area(OspfProcess& base, uint32_t area);

    /**
     * @brief Destroys the area.
     *
     * Cancels all pending timers (aging, ignore, reset) before tearing down
     * the LSDB and flood manager to prevent timer callbacks from firing on
     * already-freed state.
     */
    ~Area();

    // PUBLIC GETTERS

    config::OspfAreaType getType() const { return priv.type.load(std::memory_order_relaxed); }
    bool isDcCompatible() const { return priv.dcCompatible.load(std::memory_order_relaxed); }

    // ENQUEUE

    /**
     * @brief Schedules @ref reset on the process queue.
     */
    void enqueueReset();

    /**
     * @brief Schedules a reset driven by an area-type config change.
     *
     * Config-change entry point: called when the area's `AREA_TYPE` setting
     * is written. Passes the new type straight through to `reset()` so the
     * scheduler-thread work doesn't need to re-read the config.
     *
     * @param newType The area type just written to config.
     */
    void enqueueReset(config::OspfAreaType newType);

    /**
     * @brief Schedules `syncRangeConfig()` on the process queue.
     *
     * Config-change entry point: called when the area's `range` configuration
     * changes so the summarization state is rebuilt on the scheduler thread.
     */
    void enqueueSyncRanges();

    /// Schedules an SPF recompute for this area (thread-safe request).
    void requestSpf() { spfMgr.requestSpf(); }

    /// The most recent SPF result for this area (used to resolve ABRs live).
    const SpfResult& getSpfResult() const { return spfMgr.spfResult; }

    /**
     * @brief Aggregated result returned after processing an incoming LSA.
     * @ingroup OSPF_AREA
     *
     * Callers inspect `decision.action` to decide whether to flood, fight-back,
     * or ignore the LSA, and use `record` to enqueue the updated entry.
     */
    struct Result final
    {
        LsaRecordFlags flags;          ///< Flags computed for the stored record (self-originated, checksum-valid, etc.).
        FloodReason reason;            ///< Why the LSA should be flooded (refresh, update, or flush).
        InstallResult decision{};      ///< Full install decision including action, compare result, and flood/fight-back signals.
        LsaRecord* record{nullptr};    ///< Pointer into the LSDB for the installed or existing record.
    };

    OspfProcess& process; ///< Reference pointing to the root process.
    const uint32_t areaId; ///< 32-bit OSPF area identifier (host byte order); immutable after construction.
    [[= ::show::Statistic{}]] ::show::ospfdb::Area stat; ///< What `show ip ospf database` reads for this area, through the process registry's area list; must stay public for show::statOf.

private:
    friend class OspfRib;
    friend class OspfProcess;
    friend class OspfInterfaceBase;
    friend class InterfaceManager;
    friend class FloodManager;
    friend class SpfManager;
    friend class OriginatorContext;
    friend class GracefulRestartManager;
    friend struct RouteManagerUtility;
    friend struct ::show::ospfdb::Area;

    // FLOODING

    /**
     * @brief Floods a batch of LSAs out of every interface in this area.
     *
     * @param records Batch of (FloodInfo, LsaRecordRef) pairs to transmit.
     */
    void send(std::vector<std::pair<FloodInfo, LsaRecordRef>>& records);

    // LSA PROCESSING

    /**
     * @brief Processes a received (mutable body) LSA against the area LSDB.
     *
     * Evaluates the incoming LSA (RFC 2328 §13), installs it if it is newer,
     * and returns a @ref Result describing the outcome and flood disposition.
     *
     * @tparam Policy  PolicyV2 or PolicyV3.
     * @param ctx      Incoming LSA context (key, header, flood info, interface).
     * @param body     Decoded LSA body (mutable overload; ownership may be transferred to LSDB).
     * @return         Result with install decision, or std::nullopt if the LSA was silently dropped.
     */
    template <typename Policy>
    std::optional<Result> processLsa(IncomingLsaContext& ctx, LsaBody& body);

    /**
     * @brief Processes a received (const body) LSA against the area LSDB.
     *
     * Const overload for callers that cannot give up body ownership.
     *
     * @tparam Policy PolicyV2 or PolicyV3.
     * @param ctx     Incoming LSA context.
     * @param body    Decoded LSA body (read-only; copied into LSDB if installed).
     * @return        Result, or std::nullopt if dropped.
     */
    template <typename Policy>
    std::optional<Result> processLsa(IncomingLsaContext& ctx, const LsaBody& body);

    /**
     * @brief Brings the summary LSAs this ABR originates into this area in line with @p summaries.
     *
     * Flushes every stored inter-network LSA whose key is not in the map, then originates each entry.
     *
     * @tparam Policy PolicyV2 or PolicyV3.
     * @param summaries Map of LsaKey to decoded body for each summary to originate.
     */
    template <typename Policy>
    void processSummaries(std::unordered_map<LsaKey, LsaBody>& summaries);

    /**
     * @brief Re-derive inter-area routes from the installed summary LSAs.
     *
     * Summary LSAs may arrive before the ABR advertising them has entered the
     * reach table (SPF has not run yet), so their first derivation produced no
     * route. The SPF manager calls this after each run to install them now
     * that reachability exists.
     */
    template <typename Policy>
    void replayInterAreaRoutes();

    /**
     * @brief Re-derive external and NSSA routes from the installed type-5/7 LSAs.
     *
     * An external may arrive before SPF has put its advertising ASBR into the
     * reach table, so its first derivation produced no route. This is called
     * after each SPF run, mirroring replayInterAreaRoutes().
     */
    template <typename Policy>
    void replayExternalRoutes();

    /// @brief Re-originates this area's LSAs and type-dependent defaults.
    void refreshOriginations();

    /**
     * @brief Processes a received AS-External or NSSA-External LSA.
     *
     * Applies the area-type filter, tells the inter-area originator about the advertising ASBR in a normal area, then
     * installs the LSA in this area's LSDB and floods or requests SPF as the decision calls for.
     *
     * @tparam Policy PolicyV2 or PolicyV3.
     * @param ctx     Incoming LSA context.
     * @param body    Decoded external LSA body.
     * @note The installed LSA is the one received, as flooding requires; the forwarding-address check only edits a local copy that nothing reads.
     */
    template <typename Policy>
    void processExternalLsa(IncomingLsaContext& ctx, const LsaBody& body);

    /**
     * @brief Checks whether an incoming LSA header is newer than the stored instance.
     *
     * Implements RFC 2328 §13.1 comparison using sequence, checksum, and age.
     *
     * @param hdr  Header from the incoming LSA.
     * @param key  Identity of the LSA to look up in the LSDB.
     * @return True if the incoming instance should replace the stored one.
     */
    bool compareLSASummary(const LsaHeader& hdr, const LsaKey& key) const;

    // AREA RANGE (INTER-AREA SUMMARIZATION)

    /**
     * @brief Synchronizes `area range` configuration into the runtime range map.
     *
     * Reads the configured `area range` prefixes and rebuilds the `ranges` map,
     * triggering re-origination or withdrawal of inter-area summary LSAs.
     */
    void syncRangeConfig();

    /**
     * @brief Recomputes each range's contributors and metric, then originates or flushes its summary and installs or
     *        withdraws its discard route.
     *
     * Discard routes are only applied when DISCARD_INTERNAL is set. A router that is not an ABR withdraws what it had,
     * and only when @p abrChange is set.
     *
     * @param pathList  Intra-area routes of this area.
     * @param abrChange True if the ABR flag changed.
     */
    void syncRangeRuntime(const std::vector<std::pair<types::IPPrefix, OspfPath>>& pathList, bool abrChange = false);

    /**
     * @brief Re-evaluates which routes the ranges suppress and re-originates the summaries that change.
     *
     * Also runs @ref syncRangeRuntime when this router is an ABR or @p abrChange is set.
     *
     * @param ranges    Range prefixes to evaluate; ignored when this router is not an ABR.
     * @param abrChange True if the ABR flag changed.
     */
    void syncRangeSuppression(const std::unordered_set<types::IPPrefix>& ranges, bool abrChange = false);

    /**
     * @brief Immediately withdraws the inter-area summary LSA for a specific prefix.
     *
     * Used when the last contributing route for a range disappears.
     *
     * @param prefix The aggregate prefix whose summary should be suppressed.
     */
    void suppressInterAreaPrefix(const types::IPPrefix& prefix);

    /**
     * @brief Returns the set of configured range prefixes for this area.
     */
    const std::unordered_set<types::IPPrefix>& getRanges() const;

    /**
     * @brief Checks whether an address may be used as an external LSA forwarding address (RFC 2328 §16.4).
     *
     * Always false in an NSSA with NSSA_SUPPRESS_FA. Otherwise the address must resolve in the VRF's RIB when the
     * process sets LRC_FORWARDING_ADDRESS, else in the OSPF RIB for this area.
     *
     * @param h  Address to test.
     * @return True if @p h may be used.
     */
    bool isValidForwardAddress(const types::IPAddress& h) const;

    // RESET & LIFECYCLE

    /**
     * @brief Reloads the area type, then runs @ref resetCommon.
     */
    void reset();

    /**
     * @brief Performs a full area reset using an already-known new area type.
     *
     * Same as `reset()` but passes `newType` straight to `reloadType()`
     * instead of having it re-read from config. Used by the `AREA_TYPE`
     * config-change path.
     *
     * @param newType The area type to reload with.
     */
    void reset(config::OspfAreaType newType);

    /**
     * @brief Reloads the area type from configuration and synchronizes options flags.
     *
     * Called by reset() so that the
     * E-bit/N-bit in Hello and DD packets, LSA filtering, and default route
     * origination all reflect the new type without destroying the Area object.
     */
    void reloadType();

    /**
     * @brief Reloads the area type using an already-known value and
     *        synchronizes options flags. See @ref reloadType.
     *
     * @param newType The area type to reload with.
     */
    void reloadType(config::OspfAreaType newType);

    /**
     * @brief Shared body of both `reset` overloads: resets neighbors, floods every LSDB entry at MaxAge, clears the LSDB
     *        and re-originates. Runs after @ref reloadType.
     *
     * Only the neighbors on this area's interfaces and virtual links are reset.
     */
    void resetCommon();

    /**
     * @brief Empties the LSDB.
     */
    void clear();

    /**
     * @brief Releases all LSDB storage (records and indexes) in bulk.
     *
     * @warning Must only be called when no @ref LsaRecordRef objects are alive
     * that point into this area's LSDB.  Violating this causes use-after-free.
     */
    void releaseMemory();

    /**
     * @brief Re-evaluates whether every LSA in the area supports Demand Circuits, and tells the interfaces when the
     *        answer changes.
     */
    void runDCIntegrityScan();

    /**
     * @brief Flushes all LSAs originated by the given neighbor Router ID.
     *
     * Called when a neighbor drops from FULL state so that stale information
     * is not retained in the LSDB.
     *
     * @param neighborRid Router ID of the neighbor whose LSAs should be flushed.
     */
    void flushNeighborLsas(uint32_t neighborRid);


    /**
     * @brief Computes the @ref LsaRecordFlags to assign to a newly installed LSA.
     *
     * Sets SELF_ORIGINATED when the incoming LSA was sent by this router, and
     * CHECKSUM_VALID when the checksum field verified correctly.
     *
     * @param ctx Incoming LSA context.
     * @return Packed flags for the LSDB record.
     */
    static LsaRecordFlags makeFlags(const IncomingLsaContext& ctx) noexcept;

    /**
     * @brief Runtime state for a configured `area range` inter-area summarization prefix.
     *
     * Tracks both the operator-supplied configuration and the live contribution
     * count derived from intra-area routes covered by the range.  When
     * `contributorCount` drops to zero the aggregate summary LSA is withdrawn.
     */
    struct AreaRange
    {
        // CONFIG
        bool notAdvertise;                      ///< If true the range is suppressed (not advertised as a summary).
        std::optional<uint32_t> costOverride;   ///< Operator-specified metric override for the summary LSA; absent means use computed metric.

        // RUNTIME
        uint32_t contributorCount = 0;  ///< Number of intra-area routes currently covered by this range.
        uint32_t computedMetric = 0;    ///< costOverride if set, else the lowest contributing metric; 0 while nothing contributes.

        std::optional<uint32_t> summary = std::nullopt; ///< Link-State ID of the active summary LSA, if any.
        bool discardPresent = false;                    ///< True while the range wants a discard route; one is installed only when DISCARD_INTERNAL is set.
    };

    LsdbTable lsdb;          ///< Link-state database for this area.
    SpfManager spfMgr;     ///< Dijkstra SPF engine for this area.
    AreaFlagManager flags;  ///< Tracks area-type flags (stub, NSSA, etc.) and propagates changes.
    FloodManager floodMgr; ///< Manages reliable LSA flooding within this area.

    // RANGES

    std::unordered_map<types::IPPrefix, std::pair<uint32_t, uint32_t>> computeRangeContributors(
        const std::vector<std::pair<types::IPPrefix, OspfPath>>& intraAreaRoutes,
        const std::unordered_map<types::IPPrefix, AreaRange>& ranges
    );

    core::ProcessQueue scheduler; ///< Reference to the owning process scheduler; all area work is serialized through this.
    OriginatorContext originContext; ///< Origination mechanism: throttle back-off, group-paced refresh, and the LSDB install path.
    std::optional<OpaqueOriginatorV2> opaqueOriginator; ///< OSPFv2-only opaque LSA originator (Router Capability); unset for V3 areas. Must be constructed before `originator` (its constructor drives a fullRefresh() that touches this).
    IntraOriginator& originator; ///< Version-specific intra-area originator (Router/Network LSAs); heap-allocated by IntraOriginator::create(), deleted in ~Area().
    IntraRouteManager routeManager; ///< Derives this area's intra-area prefix routes from SPF results.

    const config::OspfAreaRegistry& configs; ///< Area-level OSPF configuration reference.

    // ORIGINATOR HELPERS

    /// @brief Where this area's range summaries are originated: the backbone, or this area if it is the backbone or there is none.
    OriginatorContext& rangeSummaryContext();

    InterOriginator& getInterOriginator();
    ExternalOriginator& getExternalOriginator();
    OpaqueOriginatorV2* getOpaqueOriginator() { return opaqueOriginator ? &*opaqueOriginator : nullptr; }
    TopologyTable& getTopoTable();
    const config::OspfRegistry& getProcessConfigs() const;
    const InterfaceManager& getIfaceMgr() const;

private:
    struct Private
    {
    private:
        friend class Area;
        friend class ::Internal_OspfTest;
        friend class ::OspfBenchmarkTest;

        Private(Area& area);

        /**
         * @brief Enforces the `max-lsa` database limit on a newly arriving LSA.
         *
         * Returns true if the LSA may be installed.  When the configured
         * ceiling is reached the LSA is ignored and the ignore/reset
         * escalation (RFC-style database overload protection) is started.
         *
         * @return True if the LSA may be installed.
         */
        bool onNewLsa();

        /**
         * @brief Records one ignored LSA and escalates if the ignore count exceeds its limit.
         *
         * Bumps `ignoreSize`, requests a process reset once it
         * reaches `max-lsa ignore-count`, and arms the ignore timer.
         */
        void ignoreLsa();

        /**
         * @brief Arms the `max-lsa ignore-time` timer if not already running.
         *
         * When it fires, the reset timer is started, deferring the area reset
         * until `max-lsa reset-time` has also elapsed.
         */
        void startIgnoreTimer();

        /**
         * @brief Arms the `max-lsa reset-time` timer if not already running.
         *
         * When it fires, a full process reset is enqueued to recover from
         * sustained database overload.
         */
        void startResetTimer();

        size_t ignoreSize{0};       ///< Number of LSAs ignored by the `max-lsa` limit.
        uint32_t ignoreTid{0};      ///< Timer handle for the LSA-ignore rate-limiting timer.
        uint32_t resetTid{0};       ///< Timer handle for the deferred area-reset timer.
        uint32_t agingTimerId{0};   ///< Timer handle for the one-second LSA aging tick.

        // LSA PROCESSING

        /**
         * @brief Writes the LSA into the LSDB according to the install decision (move overload).
         *
         * Applies the `max-lsa` gate via `onNewLsa()`, then upserts the record
         * for INSTALL/FLUSH/FIGHT_BACK actions, moving `body` into storage.
         *
         * @param result Install decision from `process()`; `record` is filled in.
         * @param ctx    Incoming LSA context.
         * @param body   Decoded body; ownership is transferred to the LSDB.
         */
        void installLsa(Result& result, const IncomingLsaContext& ctx, LsaBody& body);

        /**
         * @brief Writes the LSA into the LSDB according to the install decision (copy overload).
         *
         * Same as the move overload but copies `body` for callers that retain
         * ownership.
         *
         * @param result Install decision; its record is filled in.
         * @param ctx Incoming LSA context.
         * @param body Decoded body, copied into the LSDB.
         */
        void installLsa(Result& result, const IncomingLsaContext& ctx, const LsaBody& body);

        /**
         * @brief Evaluates an incoming LSA against the stored instance and computes the install decision.
         *
         * Runs `evaluateIncomingLsa` (RFC 2328 §13 comparison) and handles the
         * duplicate/age-refresh bookkeeping; does not write a new body — that
         * is `installLsa`'s job.
         *
         * @param ctx  Incoming LSA context.
         * @param body Decoded body (used for topology-change comparison).
         * @return Result carrying the decision and a pointer to the stored record.
         */
        Result process(IncomingLsaContext& ctx, const LsaBody& body);

        /**
         * @brief Area-type admission filter run before any LSDB work (RFC 2328 / RFC 3101).
         *
         * Rejects summaries in totally-stubby areas, ASBR summaries in any area that is not normal, external LSAs in
         * stub/NSSA areas that must not carry them, and NSSA LSAs in normal areas.
         *
         * @tparam Policy PolicyV2 or PolicyV3.
         * @param ctx Incoming LSA context.
         * @param body Decoded body.
         * @return True if the LSA is admissible in this area.
         */
        template <typename Policy>
        bool preProcess(IncomingLsaContext& ctx, const LsaBody& body);

        /**
         * @brief Post-install reactions to an accepted LSA.
         *
         * On topology-affecting installs: re-checks Demand-Circuit
         * compatibility (Router/Network LSAs), triggers NSSA translation
         * (external LSAs), and re-derives inter-area routes / summaries
         * (Type-3/Type-4 LSAs).
         *
         * @tparam Policy PolicyV2 or PolicyV3.
         * @param result Result of processing the LSA.
         * @param ctx Incoming LSA context.
         * @param body Decoded body.
         */
        template <typename Policy>
        void postProcess(Result& result, IncomingLsaContext& ctx, const LsaBody& body);

        /**
         * @brief Acts on an install decision: floods the stored record if it calls for flooding, and requests SPF if the LSA
         *        changed the topology graph.
         *
         * @param decision Result of processing the LSA.
         * @param ctx      Context for the incoming LSA.
         */
        void evaluateDecision(Result& decision, const IncomingLsaContext& ctx);


        /**
         * @brief Arms the one-second LSA aging tick.
         */
        void startAgingTimer();

        /**
         * @brief One-second aging tick: ages all LSAs, floods and purges MaxAge entries.
         *
         * Any expiry triggers an SPF request.  Re-arms the aging timer at the
         * end of every tick.
         */
        void onAgingTick();


        /**
         * @brief Full RFC 2328 §13 install decision for one incoming LSA.
         *
         * Handles checksum rejection, missing-entry install, MaxAge flush,
         * MinLSArrival rate limiting, self-origination fight-back, and
         * newer/older/duplicate comparison against `existing`.
         *
         * @param existing Stored record for the same key, or nullptr.
         * @param ctx      Incoming LSA context.
         * @param body     Decoded body (compared to detect topology changes).
         * @return The computed install action and flood/SPF signals.
         */
        InstallResult evaluateIncomingLsa(const LsaRecord* existing, IncomingLsaContext& ctx, const LsaBody& body);

        /**
         * @brief RFC 2328 §13.1 header comparison: sequence, checksum, then age.
         *
         * @param a Header being judged.
         * @param b Header compared against.
         * @return NEWER if `a` is more recent than `b`, OLDER if less recent,
         *         SAME if they are indistinguishable.
         */
        LsaCompareResult compareLsaHeaders(const LsaHeader& a, const LsaHeader& b) const;

        /**
         * @brief Returns true if the two decoded bodies are equal.
         *
         * Different active alternatives, and body types with no equality operator, count as changed.
         *
         * @param a First body.
         * @param b Second body.
         * @return True if the contents did not change.
         */
        bool compareLsaBody(const LsaBody& a, const LsaBody& b);

        std::atomic<uint8_t> options; ///< @warning No writer found anywhere in the tree; Hello/DD options actually come from AreaFlagManager (see FlagManager.hpp). Appears to be dead state.
        std::atomic<config::OspfAreaType> type;        ///< Area type (backbone, stub, NSSA, etc.); updated via reloadType().
        std::unordered_map<types::IPPrefix, AreaRange> ranges; ///< Active area-range entries keyed by aggregate prefix.
        std::unordered_set<types::IPPrefix> rangePrefixes;     ///< Fast-lookup set of all configured range prefixes.
        std::atomic<bool> dcCompatible{true}; ///< True while all routers in the area support Demand Circuit operation (RFC 1793).

        Area& area;
    } priv;
};
} // namespace routing::ospf

#endif // OSPF_AREA_H

