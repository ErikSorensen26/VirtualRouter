/**
 * @file LsdbRow.hpp
 * @brief A plain copy of one LSA's header, for readers that must not touch the live database.
 * @ingroup OSPF_DATABASE
 */

#ifndef OSPF_LSDB_ROW_HPP
#define OSPF_LSDB_ROW_HPP

#include <cstdint>

namespace routing::ospf
{
/// @brief One LSA's identity and header fields as they stood when the database was read.
struct LsdbRow
{
    uint32_t areaId = 0;
    uint16_t lsaType = 0;
    uint32_t linkStateId = 0;
    uint32_t advertisingRouter = 0;
    uint16_t age = 0;
    uint8_t options = 0;
    uint32_t sequence = 0;
    uint16_t checksum = 0;
    uint16_t length = 0;
};
}

#endif // OSPF_LSDB_ROW_HPP
