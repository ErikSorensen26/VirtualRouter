/**
 * @file OspfDatabaseShow.h
 * @brief The stat each OSPF area owns for `show ip ospf database` (show/formats/ospf-database*.xml), and its rows.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_OSPF_DATABASE_SHOW_H
#define SHOW_OSPF_DATABASE_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "utils/RCU.hpp"
#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"
#include "routing/ospf/database/LsaKey.hpp"

namespace routing::ospf
{
struct LsaRecord;
class Area;
}

namespace show::ospfdb
{
/// @brief One LSA's header as a row of the database listing; every field reads the area LSDB's own record.
struct LsaStat : StatBase<LsaStat>
{
    /// @brief RFC 2328 MaxAge, in seconds.
    static constexpr uint16_t MAX_AGE = 3600;

    /**
     * @brief Builds the row of one LSA.
     *
     * @param key    The LSA's key in its area's LSDB.
     * @param record The LSDB's record of it; the caller's guard keeps it alive while the show reads it.
     */
    LsaStat(const routing::ospf::LsaKey& key, const routing::ospf::LsaRecord& record) : key(key), record(record) {}

    uint16_t ls_age() const;                ///< Seconds.
    uint8_t options() const;                ///< The Options field, as received.
    uint32_t ls_seq_number() const;         ///< LS sequence number.
    uint16_t checksum() const;              ///< LS checksum.
    uint16_t length() const;                ///< Bytes, header included.
    const bool donotage = false;            ///< Always false; the row does not decode the DoNotAge bit.

    /// @brief True once the age has reached MaxAge.
    bool maxage() const { return ls_age() >= MAX_AGE; }

    std::string options_names() const;      ///< The Options bits that are set, by name.
    std::string ls_type() const;            ///< The LS type's heading word, e.g. "Router Links".

    types::IPv4Address link_state_id() const { return key.linkStateId; }
    types::IPv4Address advertising_router() const { return static_cast<uint32_t>(key.advertisingRouter); }

private:
    const routing::ospf::LsaKey key;              ///< The LSA's identity; fixed for the row's life.
    const routing::ospf::LsaRecord& record;
};

/**
 * @brief The LSAs of one type in one area, which the format prints under a heading of their own.
 *
 * Holds no guard of its own: the guard the caller holds for the whole show is what keeps alive every LSDB record its
 * rows read.
 */
struct TypeStat : StatBase<TypeStat>
{
public:
    /**
     * @brief Builds the group of one LS type in one area.
     *
     * @param area          The area the group is listed under.
     * @param lsa_type_name The group's heading.
     * @param lsas          The group's rows, ordered by link state id, then advertising router.
     */
    TypeStat(types::IPv4Address area, std::string lsa_type_name, std::vector<LsaStat> lsas)
        : area(area), lsa_type_name(std::move(lsa_type_name)), lsas(std::move(lsas)) {}

    const types::IPv4Address area;    ///< The area the group is listed under.
    const std::string lsa_type_name;  ///< The group's heading, e.g. "Router Link States".
    const std::vector<LsaStat> lsas;  ///< Ordered by link state id, then advertising router.
};

/// @brief One OSPF area as the database listing reads it; the area owns it and the process stat reaches it through its registry.
struct Area : StatBase<Area>, public ::show::ShowSource
{
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /// @brief Describes the area @p owner, which must outlive the stat.
    explicit Area(routing::ospf::Area& owner) : owner(owner) {}

    types::IPv4Address area() const;          ///< The area id.
    std::vector<TypeStat> types() const;      ///< One group per LS type in the area's LSDB, in type order.

private:
    routing::ospf::Area& owner;
};
}

#endif // SHOW_OSPF_DATABASE_SHOW_H
