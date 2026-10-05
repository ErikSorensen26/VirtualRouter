// BgpRegistry.cpp

#include "BgpRegistry.h"
#include "registry/serializer/ConfigSerializer.hpp"

DEFINE_CONFIG_REGISTRY_INSTANTIATE(BgpTransportBase, BGP_TRANSPORT_BASE_FIELD_LIST);
DEFINE_CONFIG_REGISTRY_INSTANTIATE(BgpAfBase, BGP_AF_BASE_FIELD_LIST);
DEFINE_CONFIG_REGISTRY_INSTANTIATE(BgpNeighbor, BGP_NEIGHBOR_FIELD_LIST);
DEFINE_CONFIG_REGISTRY_INSTANTIATE(BgpNeighborSession, BGP_NEIGHBOR_SESSION_FIELD_LIST);
DEFINE_CONFIG_REGISTRY_INSTANTIATE(BgpAddressFamily, BGP_ADDRESS_FAMILY_FIELD_LIST);
DEFINE_CONFIG_REGISTRY_INSTANTIATE(BgpAfVrf, BGP_AF_VRF_LIST);
DEFINE_CONFIG_REGISTRY_INSTANTIATE(Bgp, BGP_FIELD_LIST);

#include "bgp/neighbor/Neighbor.h"
#include "bgp/neighbor/NeighborAf.h"
#include "bgp/af/AddressFamilyInstance.h"
#include "bgp/BgpProcess.h"

DEFINE_CONFIG_APPLIER(BgpTransportBase, KEEPALIVE_INTERVAL, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpTransportBase, HOLDTIME, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpTransportBase, MINIMUM_HOLDTIME, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpTransportBase, TRANSPORT_PATH_MTU_DISCOVERY, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_RECEIVE, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_SEND, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_SELECT_ALL, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_SELECT_BACKUP, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_SELECT_BEST, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_SELECT_BEST_EXTERNAL, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, ADDITIONAL_PATHS_SELECT_GROUP_BEST, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdditionalPaths();
    else if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, DEFAULT_ORIGINATE, ctx, originate)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncDefaultOriginate(originate);
}

DEFINE_CONFIG_APPLIER(BgpAfBase, SLOW_PEER_MODE, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncSlowPeer();
}

DEFINE_CONFIG_APPLIER(BgpAfBase, SLOW_PEER_DETECTION, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncSlowPeer();
}

DEFINE_CONFIG_APPLIER(BgpAfBase, SLOW_PEER_DETECTION_THRESHOLD, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncSlowPeer();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ACTIVATE, ctx, active)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncActivate(active);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ADVERTISE_DIVERSE_PATH_BACKUP, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdvertiseDiverse();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ADVERTISE_DIVERSE_PATH_MPATH, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncAdvertiseDiverse();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ADVERTISE_INTERVAL, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ALLOWAS_IN, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::ALLOWAS);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ALLOWAS_IN_OCCURANCES, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::ALLOWAS);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ORF_BOTH, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ORF_RECEIVE, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ORF_SEND, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, INHERIT_PEER_POLICY, ctx, name)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueSyncPeerPolicyTemplate(name ? std::optional{*name} : std::nullopt);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, MAXIMUM_PREFIX, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, MAXIMUM_PREFIX_THRESHOLD, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, MAXIMUM_PREFIX_RESTART, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, MAXIMUM_PREFIX_WARNING_ONLY, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, NEXT_HOP_SELF, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, NEXT_HOP_SELF_ALL, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, NEXT_HOP_UNCHANGED, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, REMOVE_PRIVATE_AS, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkAttr(routing::bgp::OutAttr::AS_PATH);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, ROUTE_REFLECTOR_CLIENT, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkAttr(routing::bgp::OutAttr::REFLECTION);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SEND_COMMUNITY, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
    {
        routing::bgp::OutAttrMask m;
        m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
        nbr->enqueueMarkAttrs(m);
    }
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SEND_COMMUNITY_BOTH, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
    {
        routing::bgp::OutAttrMask m;
        m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
        nbr->enqueueMarkAttrs(m);
    }
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SEND_COMMUNITY_EXTENDED, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
    {
        routing::bgp::OutAttrMask m;
        m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
        nbr->enqueueMarkAttrs(m);
    }
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SEND_COMMUNITY_STANDARD, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
    {
        routing::bgp::OutAttrMask m;
        m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
        m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
        nbr->enqueueMarkAttrs(m);
    }
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SEND_LABEL, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SEND_LABEL_EXPLICIT_NULL, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, SOFT_RECONFIGURATION, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::SOFT_RECONFIG);
}

DEFINE_CONFIG_APPLIER(BgpNeighbor, WEIGHT, ctx,)
{
    if (routing::bgp::NeighborAf* nbr = Context::cast<routing::bgp::NeighborAf*>(ctx); nbr)
        nbr->enqueueMarkInbound(routing::bgp::InDirty::POLICY);
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, SHUTDOWN, ctx, shutdown)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueSyncShutdown(shutdown);
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, PATH_ATTRIBUTE_DISCARD, ctx,,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueBuildAttributeRanges();
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, PATH_ATTRIBUTE_TREAT_AS_WITHDRAW, ctx,,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueBuildAttributeRanges();
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, DISABLE_CONNECTION_CHECK, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, TRANSPORT_CONNECTION_MODE, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, TRANSPORT_MULTI_SESSION, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, UPDATE_SOURCE, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueConnectionRestart();
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, REMOTE_AS, ctx, remoteAs)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueSyncRemoteAs(remoteAs ? std::optional{*remoteAs} : std::nullopt);
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, LOCAL_AS, ctx,)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueMarkAllOutbound(routing::bgp::OutAttr::AS_PATH);
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, PEER_GROUP, ctx, name)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueSyncPeerGroup(name ? std::optional{*name} : std::nullopt);
}

DEFINE_CONFIG_APPLIER(BgpNeighborSession, INHERIT_PEER_SESSION, ctx, name)
{
    if (routing::bgp::Neighbor* nbr = Context::cast<routing::bgp::Neighbor*>(ctx); nbr)
        nbr->enqueueSyncPeerSessionTemplate(name ? std::optional{*name} : std::nullopt);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, BGP_BEST_PATH_IGP_METRIC_IGNORE, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::BEST_PATH);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, MAXIMUM_PATHS_EBGP, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::MAX_PATHS);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, MAXIMUM_PATHS_IBGP, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::MAX_PATHS);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_RANGE, ctx,,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_BGP_EXTERNAL, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_BGP_INTERNAL, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_BGP_LOCAL, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_MBGP_EXTERNAL, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_MBGP_INTERNAL, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, DISTANCE_MBGP_LOCAL, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, AGGREGATE_ADDRESS, ctx,,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::AGGREGATE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, BGP_AGGREGATE_TIMER, ctx,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueMarkAfDirty(routing::bgp::AfDirty::AGGREGATE);
}

DEFINE_CONFIG_APPLIER(BgpAddressFamily, NETWORK, ctx,,)
{
    if (routing::bgp::AfInstanceBase* af = Context::cast<routing::bgp::AfInstanceBase*>(ctx); af)
        af->enqueueSyncNetwork();
}

// PROCESS LEVEL

using routing::bgp::BgpProcess;

DEFINE_CONFIG_APPLIER(Bgp, NEIGHBOR, ctx, reg, addr)
{
    if (BgpProcess* p = Context::cast<routing::bgp::BgpProcess*>(ctx); p)
        p->enqueueNeighbor(reg, addr);
}

DEFINE_CONFIG_APPLIER(Bgp, PEER_GROUP, ctx, reg, grp)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueSyncPeerGroup(reg, grp);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_ALWAYS_COMPARE_MED, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_BEST_PATH_COMPARE_ROUTER_ID, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_BEST_PATH_MED_MISSING_AS_WORST, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_DETERMINISTIC_MED, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_ENFORCE_FIRST_AS, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllInbound(routing::bgp::InDirty::POLICY);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_SUPPRESS_INACTIVE, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllInbound(routing::bgp::InDirty::POLICY);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_CLIENT_TO_CLIENT_REFLECTION, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllOutbound(routing::bgp::OutAttr::REFLECTION);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_CLUSTER_ID, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueMarkAllOutbound(routing::bgp::OutAttr::REFLECTION);
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_ROUTER_ID, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueRestartAllSessions();
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_CONFEDERATION_IDENTIFIER, ctx,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueSyncConfederation();
}

DEFINE_CONFIG_APPLIER(Bgp, BGP_CONFEDERATION_PEERS, ctx,,)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueSyncConfederation();
}

DEFINE_CONFIG_APPLIER(Bgp, AF_VRF, ctx, reg, vrf)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p && reg)
    {
        reg->context().set(p);
        reg->get<config::BgpAfVrf::VRF>().set(vrf);
    }
}

DEFINE_CONFIG_APPLIER(BgpAfVrf, IPV4_UNICAST, ctx, reg)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueAddressFamily({BGP_AFI_IPV4, BGP_SAFI_UNICAST}, reg, reg->resolveParent<config::BgpAfVrfRegistry>()->get<config::BgpAfVrf::VRF>().load());
}

DEFINE_CONFIG_APPLIER(BgpAfVrf, IPV6_UNICAST, ctx, reg)
{
    if (BgpProcess* p = Context::cast<BgpProcess*>(ctx); p)
        p->enqueueAddressFamily({BGP_AFI_IPV6, BGP_SAFI_UNICAST}, reg, reg->resolveParent<config::BgpAfVrfRegistry>()->get<config::BgpAfVrf::VRF>().load());
}
