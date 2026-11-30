// InterfaceManager.cpp

#include <unordered_set>

#include <VirtualRouter.h>
#include <Global.h>

#include "InterfaceManager.h"
#include "ospf/area/Area.h"
#include "OspfInterfaceBase.h"
#include "OspfInterface.h"
#include "VirtualLink.h"
#include "ospf/OspfProcess.h"
#include "ospf/neighbor/NeighborTable.h"
#include "interface/Interface.h"
#include "registry/config/interface/InterfaceRegistry.h"
#include "ospf/transmission/PacketDispatcher.h"
#include "registry/config/router/OspfRegistry.h"

namespace routing::ospf
{
InterfaceManager::InterfaceManager(OspfProcess& p) : process(p) {}

InterfaceManager::~InterfaceManager() {}

const OspfInterfaceBase* InterfaceManager::getInterface(const OspfInterfaceId& id) const
{
    if (auto it = ospfInterfaceList.find(id); it != ospfInterfaceList.end())
        return &it->second;
    return nullptr;
}

const OspfInterfaceBase* InterfaceManager::getInterfaceByAddress(const types::IPAddress& addr) const
{
    for (auto& [id, iface] : ospfInterfaceList)
        if (iface.interfaceAddress.addr == addr.raw)
            return &iface;
    return nullptr;
}

const VirtualLink* InterfaceManager::getVirtualLink(uint32_t remoteRid) const
{
    if (auto it = virtualLinkList.find(OspfInterfaceId(remoteRid, 0)); it != virtualLinkList.end())
        return &it->second;
    return nullptr;
}

std::vector<types::IPAddress> InterfaceManager::getReachableInterfaces(uint32_t area)
{
    std::vector<types::IPAddress> addrs;
    for (auto& [id, iface] : ospfInterfaceList)
        if (id.area == area)
            addrs.push_back(iface.interfaceAddress);
    return addrs;
}

const config::OspfGlobalInterfaceRegistry& InterfaceManager::getGlobalInterfaceConfigs(const OspfInterface& iface) const
{
    return iface.globalConfigs;
}

const config::OspfInterfaceBaseRegistry& InterfaceManager::getInterfaceConfigs(const OspfInterfaceBase& iface) const
{
    return iface.configsBase;
}

const NeighborTable& InterfaceManager::getNTable(const OspfInterfaceBase& iface) const
{
    return iface.ntable;
}

bool InterfaceManager::isInterfaceReachable(uint32_t area, uint32_t ifaceId)
{
    for (auto& [id, iface] : ospfInterfaceList)
        if (id.area == area && iface.interfaceId == ifaceId)
            return true;
    return false;
}

void InterfaceManager::broadcastLsu(Area& area, std::vector<std::pair<FloodInfo, LsaRecordRef>>& records)
{
    for (auto& [id, iface] : ospfInterfaceList)
    {
        if (id.area != area.areaId)
            continue;

        if (iface.getDatabaseFilter())
            continue;

        if (iface.getNetworkType() == config::OspfNetworkType::BROADCAST)
        {
            if (iface.ntable.size() > 0)
                iface.dispatcher.sendReliableLsu(nullptr, records);
        }
        else
        {
            iface.ntable.forEach([&iface, &records](uint32_t, Neighbor& nbr) {
                if (nbr.getState() >= Neighbor::State::EXCHANGE)
                    iface.dispatcher.sendReliableLsu(&nbr, records);
            });
        }
    }

    if (area.areaId == 0)
    {
        for (auto& [id, link] : virtualLinkList)
        {
            link.ntable.forEach([&link, &records](uint32_t, Neighbor& nbr) {
                if (nbr.getState() >= Neighbor::State::EXCHANGE)
                    link.dispatcher.sendReliableLsu(&nbr, records);
            });
        }
    }
}

void InterfaceManager::runDCIntegrityScan(bool enabled)
{
    for (auto& [ifId, iface] : ospfInterfaceList)
    {
        if ((iface.configs.get<&config::OspfInterfaceRegistry::DEMAND_CIRCUIT>().load() ||
            iface.configs.get<&config::OspfInterfaceRegistry::FLOOD_REDUCTION>().load()) &&
            iface.floodReduction != enabled)
        {
            iface.floodReduction = enabled;

            // Re-announce the updated DC bit to neighbors and re-originate lsas.
            iface.tmgr.scheduleHello();
            iface.updateOriginations();
        }
    }
}

OspfInterfaceBase& InterfaceManager::createInterface(interface::Interface& interface, const OspfInterfaceId& key)
{
    if (auto it = ospfInterfaceList.find(key); it != ospfInterfaceList.end())
        return it->second;

    auto ifaceIt = ospfInterfaceList.try_emplace(key, process, interface, key);
    OspfInterface& ospfIface = ifaceIt.first->second;
    if (passiveConfigured(interface))
        ospfIface.setPassive(true);
    ospfIface.createStatRow();
    ospfIface.updateOriginations();
    return ospfIface;
}

OspfInterfaceBase& InterfaceManager::createInterface(interface::Interface& interface, const OspfInterfaceId& key, const config::OspfGlobalInterfaceRegistry& cfg)
{
    if (auto it = ospfInterfaceList.find(key); it != ospfInterfaceList.end())
        return it->second;

    auto ifaceIt = ospfInterfaceList.try_emplace(key, process, interface, key, cfg);
    OspfInterface& ospfIface = ifaceIt.first->second;
    if (passiveConfigured(interface))
        ospfIface.setPassive(true);
    ospfIface.createStatRow();
    ospfIface.updateOriginations();
    return ospfIface;
}

bool InterfaceManager::passiveConfigured(const interface::Interface& interface) const
{
    bool passive = false;
    process.configs.get<&config::OspfRegistry::PASSIVE_INTERFACES>().readEach(
        [&](const ::interface::InterfaceKey& key)
        {
            if (key == interface.configs.key)
            {
                passive = true;
                return true;
            }
            return false;
        });
    return passive;
}

void InterfaceManager::addInterface(interface::Interface& interface)
{
    interface.configs.getConfigs().get<&config::InterfaceRegistry::OSPFV3>().emplaceBack(process.procId);
}

void InterfaceManager::removeInterface(interface::Interface& interface)
{
    interface.configs.getConfigs().get<&config::InterfaceRegistry::OSPFV3>().erase(process.procId);
}

void InterfaceManager::removeInterface(const OspfInterfaceId& id)
{
    auto it = ospfInterfaceList.find(id);
    if (it == ospfInterfaceList.end()) return;

    uint32_t areaId = id.area;
    ospfInterfaceList.erase(it); // destructor tears down neighbors, timers, LSAs

    // Auto-remove non-backbone areas that are now empty
    if (areaId != 0)
    {
        bool hasInterfaces = false;
        for (const auto& [ifaceId, iface] : ospfInterfaceList)
        {
            if (ifaceId.area == areaId)
            {
                hasInterfaces = true;
                break;
            }
        }
        if (!hasInterfaces)
            process.removeArea(areaId);
    }
}

void InterfaceManager::removeInterfacesFor(uint32_t hardwareId)
{
    std::vector<OspfInterfaceId> keys;
    for (const auto& [id, iface] : ospfInterfaceList)
        if (id.interfaceId == hardwareId)
            keys.push_back(id);

    for (const auto& id : keys)
        removeInterface(id);
}

void InterfaceManager::syncOspfV3Interfaces()
{
    if (!process.isV3)
        return;

    std::vector<interface::Interface*> hardware;
    for (const auto& [key, iface] : process.routingInstance.getInterfaceManager().snapshot())
        if (iface && !iface->shutdownFlag.load(std::memory_order_relaxed))
            hardware.push_back(iface);

    for (auto* iface : hardware)
    {
        auto regs = iface->configs.getConfigs().get<&config::InterfaceRegistry::OSPFV3>();
        auto regIt = regs.find(process.procId);
        if (regIt == regs.end())
            continue;

        auto* afReg = regIt->second;
        const config::OspfGlobalInterfaceRegistry& afCfg =
            process.af == types::AddressFamily::IPv4
                ? afReg->get<&config::OspfInterfaceAfRegistry::IPV4>().get()
                : afReg->get<&config::OspfInterfaceAfRegistry::IPV6>().get();

        auto areaCfg = afCfg.get<&config::OspfGlobalInterfaceRegistry::AREA_ID>();
        uint32_t areaId = areaCfg.hasValue() ? areaCfg.load() : 0;
        OspfInterfaceId desired{iface->configs.key.getId(), areaId};

        std::vector<OspfInterfaceId> stale;
        for (const auto& [id, entry] : ospfInterfaceList)
            if (id.interfaceId == desired.interfaceId && !(id == desired))
                stale.push_back(id);
        for (const auto& id : stale)
            removeInterface(id);

        if (!getInterface(desired))
            createInterface(*iface, desired, afCfg);
    }
}

void InterfaceManager::refreshInterfaceList()
{
    // If OspfInterfaceId is 0, then its assumed that this interface exists.
    std::vector<std::pair<OspfInterfaceId, void*>> interfacesToProcess;

    if (process.getRouterId() == 0)
        if (!process.calculateRID()) return; // No valid RID

    {
        std::vector<std::unordered_map<OspfInterfaceId, OspfInterface>::node_type> interfacesToRemove;

        // Remove shutdown interfaces
        for (auto it = ospfInterfaceList.begin(); it != ospfInterfaceList.end();)
        {
            if (it->second.iface.shutdownFlag.load(std::memory_order_relaxed))
            {
                auto node = ospfInterfaceList.extract(it++);
                interfacesToRemove.push_back(std::move(node));
            }
            else
            {
                ++it;
            }
        }

        uint32_t procId = process.procId;

        auto isInNetworkRange = [&](types::IPv4Address ip) -> std::optional<uint32_t>
        {
            // Use first area defined that matches.
            std::optional<uint32_t> area{std::nullopt};
            process.configs.get<&config::OspfRegistry::NETWORKS>().readEach(
                [&](const config::OspfNetwork& network)
                {
                    if (network.prefix.contains(ip)) { area = network.area; return true; }
                    return false;
                }
            );
            return area;
        };

        for (const auto& [id, interface] : process.routingInstance.getInterfaceManager().snapshot())
        {
            if (!interface || interface->shutdownFlag.load(std::memory_order_relaxed))
                continue;

            types::IPPrefix currentAddress;
            std::optional<OspfInterfaceId> key;

            if (!process.isV3)
            {
                { auto pfx = interface->configs.ipv4.getPrimaryPrefix(true); currentAddress = types::IPPrefix(pfx.addr, pfx.prefixLength, true); }
                auto area = isInNetworkRange(static_cast<uint32_t>(currentAddress.addr));
                if (area.has_value()) key.emplace(interface->configs.ipv4.getPrimaryAddress().addr, area.value());
            }
            else if (process.af == types::AddressFamily::IPv4)
            {
                { auto pfx = interface->configs.ipv4.getPrimaryPrefix(true); currentAddress = types::IPPrefix(pfx.addr, pfx.prefixLength, true); }
                auto area = isInNetworkRange(static_cast<uint32_t>(currentAddress.addr));
                if (area.has_value()) key.emplace(id.getId(), area.value());
            }
            else
            {
                { auto pfx = interface->configs.ipv6.getLocalPrefix(); currentAddress = types::IPPrefix(pfx.addr, pfx.prefixLength, true); }
                (void)procId;
                bool inRange = false; // OSPFv3 interface membership managed elsewhere
                if (inRange) key.emplace(id.getId(), 0);
            }

            // Remove any stale entries for this hardware interface (wrong area or wrong IP)
            for (auto it = ospfInterfaceList.begin(); it != ospfInterfaceList.end();)
            {
                if (&it->second.iface != interface)
                {
                    ++it;
                    continue;
                }
                if (!key.has_value() || it->first.area != key.value().area ||
                    it->second.interfaceAddress != currentAddress)
                {
                    auto node = ospfInterfaceList.extract(it++);
                    interfacesToRemove.push_back(std::move(node));
                }
                else
                {
                    ++it;
                }
            }

            if (!key.has_value()) continue;

            auto it = ospfInterfaceList.find(key.value());
            if (it != ospfInterfaceList.end())
                interfacesToProcess.push_back({{}, &it->second});
            else
                interfacesToProcess.push_back({key.value(), interface});
        }
    }

    for (auto& [key, interface] : interfacesToProcess)
    {
        // Check if this interface already exists.
        bool exists = key.interfaceId == 0 && key.area == 0;
        if (exists)
        {
            auto* iface = static_cast<OspfInterfaceBase*>(interface);
            iface->updateOriginations();
        }
        else
            createInterface(*static_cast<interface::Interface*>(interface), key);
    }

    syncVirtualLinks();
}

void InterfaceManager::syncVirtualLinks()
{
    std::unordered_set<OspfInterfaceId> configured;

    process.forEachArea([&](uint32_t transitAreaId, Area& transitArea) {
        // Virtual links cannot transit the backbone itself (RFC 2328 SS15).
        if (transitAreaId == 0)
            return;

        for (const auto& [remoteRid, cfg] : transitArea.configs.get<&config::OspfAreaRegistry::VIRTUAL_LINKS>())
        {
            OspfInterfaceId key{remoteRid, 0}; // area 0: virtual links are backbone adjacencies
            configured.insert(key);

            if (virtualLinkList.find(key) == virtualLinkList.end())
                virtualLinkList.try_emplace(key, process, key, transitAreaId, *cfg);
        }
    });

    for (auto it = virtualLinkList.begin(); it != virtualLinkList.end();)
    {
        if (configured.find(it->first) == configured.end())
            it = virtualLinkList.erase(it);
        else
            ++it;
    }
}

void InterfaceManager::deactivateAll()
{
    std::vector<std::unordered_map<OspfInterfaceId, OspfInterface>::node_type> extracted;
    while (!ospfInterfaceList.empty())
        extracted.push_back(ospfInterfaceList.extract(ospfInterfaceList.begin()));
    extracted.clear();

    virtualLinkList.clear();
}

void InterfaceManager::syncNeighbors()
{
    for (auto& [_, iface] : ospfInterfaceList)
    {
        iface.ntable.syncUnicast();
    }
}

void InterfaceManager::resetNeighbors(uint32_t areaId)
{
    for (auto& [id, iface] : ospfInterfaceList)
    {
        if (id.area == areaId)
            iface.ntable.resetNeighbors();
    }
    for (auto& [id, link] : virtualLinkList)
    {
        if (id.area == areaId)
            link.ntable.resetNeighbors();
    }
}
} // namespace routing::ospf
