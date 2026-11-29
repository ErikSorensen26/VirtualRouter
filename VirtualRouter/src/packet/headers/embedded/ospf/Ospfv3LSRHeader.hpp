/**
 * @file Ospfv3LSRHeader.hpp
 * @brief OSPFv3 Link State Request (LSR) entry parser/encoder.
 * @ingroup PACKET_HEADERS_OSPF
 */

// Ospfv3LSRHeader.hpp

#ifndef OSPFV3_LSR_HEADER_HPP
#define OSPFV3_LSR_HEADER_HPP

#include "packet/HeaderHelpers.hpp"

namespace packet
{

/*
 * @struct Ospfv3LSRHeaderRaw
 */
#pragma pack(push, 1)
struct Ospfv3LSRHeaderRaw
{
    uint8_t type[2];
    uint8_t reserved[2];
    uint8_t lsID[4];
    uint8_t advRouter[4];
};
#pragma pack(pop)

/*
 * @struct Ospfv3LSRHeader
 * @brief Represents an OSPF (Open Shortest Path First) link state header.
 */
struct Ospfv3LSRHeader
{
    DEFINE_FIXED_HEADER(Ospfv3LSRHeaderRaw);

    uint16_t getType() const           { return utils::read<uint16_t>(raw->type); }
    uint32_t getLsID() const                { return utils::read<uint32_t>(raw->lsID); }
    uint32_t getAdvRouter() const           { return utils::read<uint32_t>(raw->advRouter); }

    void setType(uint16_t val)
        { utils::write<uint16_t>(raw->type, val); }
    void setLsID(uint32_t val)
        { utils::write<uint32_t>(raw->lsID, val); }
    void setAdvRouter(uint32_t val)
        { utils::write<uint32_t>(raw->advRouter, val); }
};

} // namespace packet

#endif // OSPFV3_LSR_HEADER_HPP

