// Global.cpp

#include "registry/show/stats/global/GlobalShow.h"
#include <string>
#include <unordered_map>
#include <mutex>

#include "Global.h"

#include <memory>
#include "cli/session/CliEngine.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/global/VrfRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"
#include "VirtualRouter.h"
#include "interface/Interface.h"
#include "hardware/HardwareManager.h"
#include "registry/config/FieldAccessor.hpp"
#include "bgp/BgpProcess.h"
#include "ospf/OspfProcess.h"

namespace core
{
config::GlobalRegistry& Global::getConfigs()
{
    return *configs;
}

void Global::finishConfigLoad()
{
    for (auto& [name, vrf] : routingInstances)
    {
        vrf.forEachOspf([](routing::ospf::OspfProcess& process) { process.flushConfigSyncs(); });
        vrf.forEachOspfv3([](routing::ospf::OspfProcess& process) { process.flushConfigSyncs(); });
    }
}

void Global::loadStartupConfig()
{
    if (engine)
        engine->recoverState();
}

Global::Global(GlobalProperties& props)
    : fileSystem(props.fileSystem),
      stfs(props.stfs),
      formats(props.formats),
      threadPool(props.threadPoolCoreCount, props.threadPoolCapacity),
      timeManager(threadPool),
      scheduler(threadPool, timeManager),
      configs(props.registry ? props.registry : new config::GlobalRegistry()),
      routingEnabled(props.enableRouting),
      stat(*configs),
      engine(props.tree ? new cli::CliEngine(*this, props.stfs, *props.tree) : nullptr)
{
    configOwner = (props.registry == nullptr);

    initConfigs();

    configs->context().set(this);
    configs->get<&config::GlobalRegistry::HOSTNAME>().set(DEFAULT_HOSTNAME);

    hwManager.addHardware(props.stfs.hwConfigFile, props.fileSystem, props.enableDummies);

    txManager.setCorePool(props.txThreadPool);
    txManager.setCpuPolicy(props.txQueuePolicy);
    txManager.setTxCoreBias(props.txQueueBias);
    txManager.setQdiscBypass(props.txQdiscBypass);

    rxManager.setCorePool(props.rxThreadPool);
    rxManager.setCpuPolicy(props.rxQueuePolicy);

    configs->get<&config::GlobalRegistry::VRF_CONFIGS>().emplaceBack(DEFAULT_VRF);
}

Global::~Global()
{
    if (dhcpServer)
        delete dhcpServer;
    if (dhcpv6Server)
        delete dhcpv6Server;
    if (bgpProcess)
        delete bgpProcess;
    if (engine)
        delete engine;
    for (auto& it : routingInstances)
        it.second.stopRoutingProtocols();
    interfaceList.clear();
    routingInstances.clear();
    if (configOwner)
    {
        delete configs;
        configs = nullptr;
    }
}

void Global::initConfigs()
{
    if (configs) return;

    // TODO apply configs here
    configOwner = true;
    configs = new config::GlobalRegistry();
}

void Global::setHostname(const std::string& name)
{
    getConfigs().get<&config::GlobalRegistry::HOSTNAME>().set(name);
}

std::string Global::getHostname()
{
    return getConfigs().get<&config::GlobalRegistry::HOSTNAME>().load();
}

void Global::reset()
{
    if (bgpProcess)
    {
        delete bgpProcess;
        bgpProcess = nullptr;
    }
    for (auto& it : routingInstances)
        it.second.stopRoutingProtocols();
    interfaceList.clear();
    routingInstances.clear();

    if (configOwner)
    {
        delete configs;
        configs = nullptr;
        initConfigs();
        configs->context().set(this);
        // The stat reads the registry it was built on, so it is rebuilt on the new one.
        std::destroy_at(&stat);
        std::construct_at(&stat, *configs);
    }

    configs->get<&config::GlobalRegistry::VRF_CONFIGS>().clear();
    configs->get<&config::GlobalRegistry::VRF_CONFIGS>().emplaceBack(DEFAULT_VRF);
    setHostname(DEFAULT_HOSTNAME);
    setIPv6UnicastRouting(false);
    setAAA(false);
}
      
// INTERFACES

interface::Interface* Global::addInterface(interface::InterfaceKey key, config::InterfaceRegistry& cfg)
{
    const hardware::HwIfaceInfo* info = hwManager.getHwInfo(key);
    if (!info)
        return nullptr;
    auto [type, id] = key.decode();
    interface::InterfaceCreation iface = {type, id, *getRoutingInstance(DEFAULT_VRF), *info, cfg};
    auto [it, ok] = interfaceList.try_emplace(key, iface);
    return ok ? &it->second : nullptr;
}

interface::Interface* Global::getInterface(interface::InterfaceKey key)
{
    std::lock_guard<std::mutex> lock(interfaceMutex);
    if (interfaceList.find(key) != interfaceList.end())
        return &interfaceList.at(key);
    return nullptr;
}

bool Global::removeInterface(interface::InterfaceKey key)
{
    return interfaceList.erase(key) != 0;
}

VirtualRouter* Global::addRoutingInstance(const std::string& name, config::VrfRegistry& cfg)
{
    auto [it, ok] = routingInstances.try_emplace(name, *this, name, cfg);
    return ok ? &it->second : nullptr;
}

VirtualRouter* Global::getRoutingInstance(const std::string& name, types::AddressFamily ad)
{
    std::lock_guard<std::mutex> lock(routingInstanceMutex);
    auto it = routingInstances.find(name);
    if (it == routingInstances.end())
        return nullptr;
    if (ad != types::AddressFamily::NONE && !it->second.enabledAddressFamilies.count(ad))
        return nullptr;
    return &it->second;
}

bool Global::removeRoutingInstance(const std::string& name)
{
    if (name == DEFAULT_VRF) return false;
    return routingInstances.erase(name) != 0;
}

void Global::removeEigrp(uint16_t as)
{
    // A process's destructor calls back into Global, so the lock is not held while one is destroyed.
    std::vector<VirtualRouter*> vrfs;
    {
        std::lock_guard<std::mutex> lock(routingInstanceMutex);
        vrfs.reserve(routingInstances.size());
        for (auto& [name, vrf] : routingInstances)
            vrfs.push_back(&vrf);
    }
    for (VirtualRouter* vrf : vrfs)
    {
        vrf->removeEigrpAutonomousSystem(as, types::AddressFamily::IPv4);
        vrf->removeEigrpAutonomousSystem(as, types::AddressFamily::IPv6);
    }
}

routing::bgp::BgpProcess* Global::addBgp(config::BgpRegistry& reg, uint32_t as)
{
    if (auto bgp = bgpProcess; bgp)
        return nullptr;
    bgpProcess = new routing::bgp::BgpProcess(reg, as, *this);
    return bgpProcess;
}

routing::bgp::BgpProcess* Global::getBgp()
{
    return bgpProcess;
}

services::dhcp::DhcpServer* Global::getDhcpServer()
{
    return dhcpServer;
}

services::dhcp::Dhcpv6Server* Global::getDhcpv6Server()
{
    return dhcpv6Server;
}

bool Global::removeBgp(uint32_t as)
{
    if (bgpProcess && bgpProcess->asNumber == as)
    {
        delete bgpProcess;
        bgpProcess = nullptr;
        return true;
    }
    return false;
}
} // namespace core
