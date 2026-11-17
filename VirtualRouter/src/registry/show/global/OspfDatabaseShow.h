/**
 * @file OspfDatabaseShow.h
 * @brief The rows of `show ip ospf database` (show/formats/ospf-database*.xml), which the OSPF process stat lists as `areas`.
 */

#ifndef SHOW_OSPF_DATABASE_SHOW_H
#define SHOW_OSPF_DATABASE_SHOW_H

#include <cstdint>
#include <string>
#include <vector>

#include "registry/show/ShowBuilder.hpp"
#include "routing/ospf/database/LsdbRow.hpp"

namespace show::ospfdb
{
/// @brief One LSA's header as a row of the database listing.
struct LsaStat : StatBase<LsaStat>
{
    LsaStat() = default;

    std::string ls_age;
    std::string maxage = "false";    ///< "true" once the age has reached MaxAge.
    std::string donotage = "false";
    std::string options_names;
    std::string options;
    std::string ls_type;
    std::string link_state_id;
    std::string advertising_router;
    std::string ls_seq_number;
    std::string checksum;
    std::string length;
};

/// @brief The LSAs of one type in one area, which the format prints under a heading of their own.
struct AreaStat : StatBase<AreaStat>
{
    AreaStat() = default;

    std::string lsa_type_name;   ///< "Router Link States", ...
    std::string area;            ///< Dotted area id.
    std::vector<LsaStat> lsas;
};

/// @brief Groups @p rows by area then LS type, each group with the heading the listing prints over it.
std::vector<AreaStat> areasOf(const std::vector<routing::ospf::LsdbRow>& rows);
}

#endif // SHOW_OSPF_DATABASE_SHOW_H
