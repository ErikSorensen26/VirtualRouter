// OspfDatabaseShow.cpp

#include "OspfDatabaseShow.h"

#include <algorithm>
#include <tuple>

#include "routing/ospf/area/Area.h"
#include "routing/ospf/database/LsdbTable.h"

namespace show::ospfdb
{
namespace
{
// TODO use an enum
const char* typeHeading(uint16_t type)
{
    switch (type)
    {
        case 1:  return "Router Link States";
        case 2:  return "Net Link States";
        case 3:  return "Summary Net Link States";
        case 4:  return "Summary ASB Link States";
        case 5:  return "Type-5 AS External Link States";
        case 7:  return "Type-7 AS External Link States";
        case 9:  return "Type-9 Opaque Link Area Link States";
        case 10: return "Type-10 Opaque Area Link States";
        case 11: return "Type-11 Opaque AS Link States";
        default: return "Link States";
    }
}

// TODO Use an enum
const char* typeName(uint16_t type)
{
    switch (type)
    {
        case 1:  return "Router Links";
        case 2:  return "Network Links";
        case 3:  return "Summary Links(Network)";
        case 4:  return "Summary Links(AS Boundary Router)";
        case 5:  return "AS External Link";
        case 7:  return "NSSA External Link";
        case 9:  return "Opaque Link Local";
        case 10: return "Opaque Area";
        case 11: return "Opaque AS";
        default: return "Unknown";
    }
}

// The RFC 2328 A.2 option bits, high to low.
std::string optionNames(uint8_t options)
{
    static constexpr struct { uint8_t bit; const char* name; } bits[] = {
        {0x80, "DN"}, {0x40, "O"}, {0x20, "DC"}, {0x10, "L"}, {0x08, "N/P"}, {0x04, "MC"}, {0x02, "E"}, {0x01, "MT"}};
    std::string out;
    for (const auto& b : bits)
        if (options & b.bit) out += (out.empty() ? "" : ", ") + std::string(b.name);
    return out.empty() ? "None" : out;
}
}

using routing::ospf::loadHeader;

uint16_t LsaStat::ls_age() const { return loadHeader(record.header).age; }
uint8_t LsaStat::options() const { return loadHeader(record.header).options; }
uint32_t LsaStat::ls_seq_number() const { return loadHeader(record.header).sequence; }
uint16_t LsaStat::checksum() const { return loadHeader(record.header).checksum; }
uint16_t LsaStat::length() const { return loadHeader(record.header).length; }
std::string LsaStat::options_names() const { return optionNames(options()); }
std::string LsaStat::ls_type() const { return typeName(key.lsaType); }

types::IPv4Address Area::area() const { return owner.areaId; }

std::vector<TypeStat> Area::types() const
{
    struct Found
    {
        routing::ospf::LsaKey key;
        const routing::ospf::LsaRecord* record;
    };

    // Held across the walk and the grouping; the rows borrow records the show's guard keeps alive.
    utils::RCU::Guard guard;
    std::vector<Found> found;
    owner.lsdb.forEachShown([&](const routing::ospf::LsaKey& key, const routing::ospf::LsaRecord& record) {
        found.push_back({key, &record});
    });
    std::ranges::sort(found, [](const Found& a, const Found& b) {
        return std::tie(a.key.lsaType, a.key.linkStateId, a.key.advertisingRouter) <
               std::tie(b.key.lsaType, b.key.linkStateId, b.key.advertisingRouter);
    });

    // One group per LS type, each listed in the order just sorted.
    std::vector<TypeStat> out;
    for (size_t i = 0; i < found.size();)
    {
        size_t end = i;
        std::vector<LsaStat> rows;
        while (end < found.size() && found[end].key.lsaType == found[i].key.lsaType)
        {
            rows.emplace_back(found[end].key, *found[end].record);
            ++end;
        }
        out.emplace_back(owner.areaId, typeHeading(found[i].key.lsaType), std::move(rows));
        i = end;
    }
    return out;
}
}
