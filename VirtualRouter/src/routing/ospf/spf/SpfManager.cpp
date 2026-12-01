// SpfManager.cpp

#include <TimeManager.h>

#include "ospf/area/Area.h"
#include "SpfManager.h"
#include "SpfEngine.h"
#include "ospf/area/Area.h"
#include "ospf/OspfProcess.h"
#include "registry/config/router/OspfRegistry.h"

namespace routing::ospf
{
SpfManager::SpfManager(Area& area, OspfRib& rib)
    : engine(*this), area(area), rib(rib)
{}

void SpfManager::requestSpf()
{
    requested.store(true, std::memory_order_release);

    if (spfRunning.load(std::memory_order_relaxed))
    {
        reschedule.store(true, std::memory_order_release);
        return;
    }

    if (spfScheduled.load(std::memory_order_acquire))
        return;

    uint32_t delay = computeNextDelay();
    scheduleSpf(delay);
}

void SpfManager::onSpfTimer()
{
    spfScheduled.store(false, std::memory_order_relaxed);

    // Already running: ask that run to reschedule, or a late LSA's SPF request is lost.
    if (spfRunning.exchange(true))
    {
        reschedule.store(true, std::memory_order_release);
        return;
    }

    requested.store(false, std::memory_order_release);

    // Run SPF
    area.process.isV3
        ? runSpf<PolicyV3>()
        : runSpf<PolicyV2>();

    lastSpfTime.store(std::chrono::steady_clock::now(), std::memory_order_release);
    spfRunning.store(false, std::memory_order_release);

    if (reschedule.exchange(false))
    {
        uint32_t delay = computeNextDelay();
        scheduleSpf(delay);
        return;
    }

    // No pending changes
    currentDelayMs.store(0, std::memory_order_release);
}

void SpfManager::scheduleSpf(uint32_t delayMs)
{
    if (spfScheduled.exchange(true))
        return;

    auto delay = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
    timerId = area.scheduler.postAfter(delay, [this](uint32_t) {
        this->onSpfTimer();
    });
}

template <typename Policy>
void SpfManager::runSpf()
{
    // Create graph
    SpfTopology<Policy> topo(*this);
    // Run Dijkstra on graph
    SpfResult spfRes = engine.run<Policy>(topo);

    std::vector<std::pair<types::IPPrefix, OspfPath>> pathList;

    // Look up networks from Dikjstra results
    area.routeManager.deriveIntraAreaRoutes<Policy>(spfRes, pathList);

    auto summaryChanges = rib.replaceArea(area, pathList);

    // Update Ranges
    area.syncRangeRuntime(pathList);

    area.getTopoTable().consumeSpfResult(area.areaId, spfRes);

    // Published before the replay below, which resolves border routers through it.
    spfResult = std::move(spfRes);

    // Summaries and externals may arrive before their router is reachable, so replay them after SPF.
    area.replayInterAreaRoutes<Policy>();
    area.replayExternalRoutes<Policy>();

    if (area.process.isABR())
    {
        // Reoriginate intra as inter 
        area.getInterOriginator().reoriginateSummaries<Policy>(area.originContext, summaryChanges);
    }
}

const LsdbTable& SpfManager::getLsdb() const
{
    return area.lsdb;
}

const config::OspfRegistry& SpfManager::getProcessConfigs() const
{
    return area.getProcessConfigs();
}

uint32_t SpfManager::computeNextDelay()
{
    auto& cfgs = area.getProcessConfigs();
    uint32_t initDelayMs = cfgs.get<&config::OspfRegistry::SPF_THROTTLE_DELAY>().load();
    uint32_t holdTimeMs = cfgs.get<&config::OspfRegistry::SPF_THROTTLE_HOLD>().load();
    uint32_t maxHoldTimeMs = cfgs.get<&config::OspfRegistry::SPF_THROTTLE_MAX>().load();

    uint32_t prev = currentDelayMs.load(std::memory_order_relaxed);
    uint32_t backoff;

    if (prev == 0)
        backoff = initDelayMs;
    else
        backoff = std::min(prev * 2, maxHoldTimeMs);

    auto now = std::chrono::steady_clock::now();
    auto last = lastSpfTime.load(std::memory_order_relaxed);

    uint32_t holdRemaining = 0;
    if (last != std::chrono::steady_clock::time_point{})
    {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last).count();
        if (elapsed < holdTimeMs)
            holdRemaining = static_cast<uint32_t>(holdTimeMs - elapsed);
    }

    uint32_t next = std::max(backoff, holdRemaining);

    currentDelayMs.store(backoff, std::memory_order_release);
    return next;
}

template void SpfManager::runSpf<PolicyV2>();
template void SpfManager::runSpf<PolicyV3>();
} // namespace routing::ospf
