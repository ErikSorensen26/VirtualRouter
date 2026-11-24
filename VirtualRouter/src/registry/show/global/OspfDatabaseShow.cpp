// OspfDatabaseShow.cpp

#include "OspfDatabaseShow.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <tuple>

#include "registry/show/Dotted.hpp"

namespace show::ospfdb
{
namespace
{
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

constexpr uint16_t MAX_AGE = 3600;

// "0x" and @p digits hex digits, the way an LSA header prints its options, sequence and checksum.
std::string hex(uint32_t value, int digits)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%0*X", digits, value);
    return buf;
}
}

std::vector<AreaStat> areasOf(const std::vector<routing::ospf::LsdbRow>& rows)
{
    std::map<std::pair<uint32_t, uint16_t>, std::vector<routing::ospf::LsdbRow>> groups;
    for (const auto& row : rows)
        groups[{row.areaId, row.lsaType}].push_back(row);

    std::vector<AreaStat> out;
    for (auto& [key, group] : groups)
    {
        std::ranges::sort(group, [](const auto& a, const auto& b) {
            return std::tie(a.linkStateId, a.advertisingRouter) < std::tie(b.linkStateId, b.advertisingRouter);
        });

        AreaStat area;
        area.lsa_type_name = typeHeading(key.second);
        area.area = ::show::dotted(key.first);
        for (const auto& r : group)
        {
            LsaStat lsa;
            lsa.ls_age = std::to_string(r.age);
            lsa.maxage = r.age >= MAX_AGE ? "true" : "false";
            lsa.options_names = optionNames(r.options);
            lsa.options = hex(r.options, 2);
            lsa.ls_type = typeName(r.lsaType);
            lsa.link_state_id = ::show::dotted(r.linkStateId);
            lsa.advertising_router = ::show::dotted(r.advertisingRouter);
            lsa.ls_seq_number = hex(r.sequence, 8);
            lsa.checksum = hex(r.checksum, 4);
            lsa.length = std::to_string(r.length);
            area.lsas.push_back(std::move(lsa));
        }
        out.push_back(std::move(area));
    }
    return out;
}
}
