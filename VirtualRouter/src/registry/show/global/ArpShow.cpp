// ArpShow.cpp

#include "ArpShow.h"

#include <algorithm>
#include <iterator>

#include "core/Global.h"
#include "core/VirtualRouter.h"
#include "infrastructure/Arp.h"
#include "interface/Interface.h"
#include "interface/InterfaceManager.h"

namespace show::arp
{
Stat::Stat(core::Global& global, const interface::InterfaceKey& only) : StatRoot(global)
{
    std::vector<ArpStat> learned;
    global.forEachRoutingInstance([&](core::VirtualRouter& vrf) {
        for (const auto& [key, iface] : vrf.getInterfaceManager().snapshot())
        {
            if (!iface) continue;
            if (only.getId() != 0 && iface->configs.key != only) continue;
            const std::string name = iface->configs.key.toString();

            // The router's own address is listed first and never ages.
            if (iface->configs.ipv4.hasPrimaryAddress())
            {
                ArpStat row;
                row.address = iface->configs.ipv4.getPrimaryAddress().toString();
                row.hardware_addr = iface->configs.getMac().toString();
                row.interface = name;
                rows_.push_back(std::move(row));
            }

            for (const auto& entry : iface->arp.snapshot())
            {
                ArpStat row;
                row.address = entry.ip.toString();
                row.hardware_addr = entry.mac.toString();
                row.interface = name;
                row.incomplete = entry.incomplete ? "true" : "false";
                row.age_min = entry.ageSeconds < 0 ? -1 : static_cast<int32_t>(entry.ageSeconds / 60);
                learned.push_back(std::move(row));
            }
        }
    });
    std::ranges::sort(rows_, {}, &ArpStat::address);
    std::ranges::sort(learned, {}, &ArpStat::address);
    rows_.insert(rows_.end(), std::make_move_iterator(learned.begin()), std::make_move_iterator(learned.end()));
}
}
