// NeighborAf.cpp

#include <VirtualRouter.h>
#include <algorithm>
#include <chrono>

#include "NeighborAf.h"
#include "Neighbor.h"
#include "bgp/neighbor/NeighborTable.h"
#include "bgp/session/Session.h"
#include "registry/config/router/BgpRegistry.h"

namespace routing::bgp
{
NeighborAf::NeighborAf(config::BgpNeighborRegistry& cfgs, const AfiSafi& fam, AfInstanceBase& af, Neighbor& p)
    : family(fam),
      mpNegotiated(false),
      parent(p),
      configs(fam, cfgs),
      af(af)
{
    configs.getConfigs().context().set(this);
    configs.getConfigs().get<&config::BgpNeighborRegistry::AF_BASE>().get().context().set(this);

    // Resolve peer group
    parent.ntable.syncPeerGroup(*this);

    // Resolve session-level peer template from INHERIT_PEER_SESSION.
    parent.ntable.syncPeerPolicyTemplate(*this);
}

void NeighborAf::enqueueSyncAdditionalPaths()
{
    enqueueMarkAttr(OutAttr::ADD_PATH);
}

void NeighborAf::enqueueSyncDefaultOriginate(bool originate)
{
    // Sent/withdrawn explicitly (not Loc-RIB derived), so applied immediately.
    parent.scheduler.post([this, originate]() {
        if (!parent.session || !parent.session->established())
            return;
        if (originate)
            af.sendDefaultOriginate(*parent.session);
        else
            af.withdrawDefaultOriginate(*parent.session);
    });
}

void NeighborAf::enqueueSyncSlowPeer()
{
    enqueueMarkAttr(OutAttr::NEXT_HOP);
}

void NeighborAf::enqueueSyncActivate(bool active)
{
    parent.scheduler.post([this, active]() {
        if (active)
        {
            // Dumping the Loc-RIB only makes sense once the session can carry it.
            if (parent.session && parent.session->established())
                af.onPeerEstablished(*parent.session);
        }
        else
        {
            dirtyOut.set(static_cast<size_t>(OutAttr::ACTIVATE));
            af.markNeighborOutDirty(parent.getRouterId());
        }
    });
}

void NeighborAf::enqueueSyncAdvertiseDiverse()
{
    enqueueMarkAttr(OutAttr::ADD_PATH);
}

void NeighborAf::markAttr(OutAttr attr)
{
    dirtyOut.set(static_cast<size_t>(attr));
    af.markNeighborOutDirty(parent.getRouterId());
}

void NeighborAf::markAttrs(OutAttrMask attrs)
{
    dirtyOut |= attrs;
    af.markNeighborOutDirty(parent.getRouterId());
}

void NeighborAf::enqueueMarkAttr(OutAttr attr)
{
    parent.scheduler.post([this, attr]() { markAttr(attr); });
}

void NeighborAf::enqueueMarkAttrs(OutAttrMask attrs)
{
    parent.scheduler.post([this, attrs]() { markAttrs(attrs); });
}

void NeighborAf::enqueueMarkInbound(InDirty category)
{
    parent.scheduler.post([this, category]() {
        af.markInboundDirty(category, parent.getRouterId());
    });
}

void NeighborAf::enqueueConnectionRestart()
{
    parent.enqueueConnectionRestart();
}

void NeighborAf::enqueueSyncPeerPolicyTemplate(std::optional<std::string> name)
{
    parent.scheduler.post([this, name = std::move(name)]() {
        parent.ntable.syncPeerPolicyTemplate(*this);
    });
}

void NeighborAf::setPeerGroupSync(PeerGroup* pg)
{
    configs.setPeerGroup(pg);
}

void NeighborAf::updateOrfFilter(const std::vector<OrfPrefixEntry>& entries)
{
    for (const auto& e : entries)
    {
        if (e.action == BGP_ORF_ACTION_REMOVE_ALL)
        {
            orfFilter.clear();
            continue;
        }
        auto it = std::find_if(orfFilter.begin(), orfFilter.end(),
            [&](const OrfPrefixEntry& f) { return f.sequence == e.sequence; });
        if (e.action == BGP_ORF_ACTION_REMOVE)
        {
            if (it != orfFilter.end()) orfFilter.erase(it);
            continue;
        }
        // ADD
        if (it != orfFilter.end())
            *it = e;
        else
            orfFilter.push_back(e);
    }
    std::sort(orfFilter.begin(), orfFilter.end(),
        [](const OrfPrefixEntry& a, const OrfPrefixEntry& b) { return a.sequence < b.sequence; });
}

void NeighborAf::invalidate()
{
    orfFilter.clear();
    maxPfxWarned = false;
    cancelPfxRestart();
    isSlowPeer = false;
    slowFirstSeen = {};
}

void NeighborAf::schedulePfxRestart(uint16_t minutes)
{
    cancelPfxRestart();
    auto expiry = std::chrono::steady_clock::now() + std::chrono::minutes(minutes);
    priv.maxPfxRestartTimerId = parent.scheduler.postAfter(expiry, [this](uint32_t) {
        priv.maxPfxRestartTimerId = 0;
        parent.unshutdown();
    });
}

void NeighborAf::cancelPfxRestart()
{
    if (priv.maxPfxRestartTimerId != 0)
    {
        parent.scheduler.cancel(priv.maxPfxRestartTimerId);
        priv.maxPfxRestartTimerId = 0;
    }
}

Session* NeighborAf::getSession() noexcept
{
    return parent.session;
}

std::optional<uint32_t> NeighborAf::getRemoteAs() const noexcept
{
    auto remoteAs = parent.configs.get<&config::BgpNeighborSessionRegistry::REMOTE_AS>();
    if (!remoteAs.hasValue())
        return std::nullopt;
    return remoteAs.load();
}

bool NeighborAf::isEbgp() const noexcept
{
    return parent.isEbgp();
}

bool NeighborAf::isConfedEbgp() const noexcept
{
    return parent.isConfedEbgp();
}

NeighborAf::~NeighborAf()
{
    cancelPfxRestart();
}
} // namespace routing::bgp
