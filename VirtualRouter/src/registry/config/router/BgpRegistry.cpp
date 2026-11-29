// BgpRegistry.cpp

#include "BgpRegistry.h"

#include "bgp/neighbor/Neighbor.h"
#include "bgp/neighbor/NeighborAf.h"
#include "bgp/af/AddressFamilyInstance.h"
#include "bgp/BgpProcess.h"



































































// PROCESS LEVEL

using routing::bgp::BgpProcess;

namespace config
{
consteval { config::defineHooks<config::BgpTransportBaseRegistry>(); }
consteval { config::defineHooks<config::BgpAfBaseRegistry>(); }
consteval { config::defineHooks<config::BgpNeighborRegistry>(); }
consteval { config::defineHooks<config::BgpNeighborSessionRegistry>(); }
consteval { config::defineHooks<config::BgpAddressFamilyRegistry>(); }
consteval { config::defineHooks<config::BgpRegistry>(); }
consteval { config::defineHooks<config::BgpAfVrfRegistry>(); }

template <>
const void* Registry<config::BgpTransportBaseRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpTransportBaseRegistry>() :] cb = {
        .KEEPALIVE_INTERVAL = withCb<
            [](routing::bgp::Neighbor& nbr, uint16_t&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .HOLDTIME = withCb<
            [](routing::bgp::Neighbor& nbr, uint16_t&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .MINIMUM_HOLDTIME = withCb<
            [](routing::bgp::Neighbor& nbr, uint16_t*)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .TRANSPORT_PATH_MTU_DISCOVERY = withCb<
            [](routing::bgp::Neighbor& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::BgpAfBaseRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpAfBaseRegistry>() :] cb = {
        .ADDITIONAL_PATHS_RECEIVE = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .ADDITIONAL_PATHS_SEND = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .ADDITIONAL_PATHS_SELECT_ALL = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .ADDITIONAL_PATHS_SELECT_BACKUP = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .ADDITIONAL_PATHS_SELECT_BEST = withCb<
            [](routing::bgp::NeighborAf& nbr, uint8_t*)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, uint8_t*)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .ADDITIONAL_PATHS_SELECT_BEST_EXTERNAL = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .ADDITIONAL_PATHS_SELECT_GROUP_BEST = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdditionalPaths();
            },
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::ADD_PATH_SELECT);
            }
        >(),
        .DEFAULT_ORIGINATE = withCb<
            [](routing::bgp::NeighborAf& nbr, bool& originate)
            {
                nbr.enqueueSyncDefaultOriginate(originate);
            }
        >(),
        .SLOW_PEER_MODE = withCb<
            [](routing::bgp::NeighborAf& nbr, config::BgpSlowPeerMode*)
            {
                nbr.enqueueSyncSlowPeer();
            }
        >(),
        .SLOW_PEER_DETECTION = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncSlowPeer();
            }
        >(),
        .SLOW_PEER_DETECTION_THRESHOLD = withCb<
            [](routing::bgp::NeighborAf& nbr, uint16_t&)
            {
                nbr.enqueueSyncSlowPeer();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::BgpNeighborRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpNeighborRegistry>() :] cb = {
        .ACTIVATE = withCb<
            [](routing::bgp::NeighborAf& nbr, bool& active)
            {
                nbr.enqueueSyncActivate(active);
            }
        >(),
        .ADVERTISE_DIVERSE_PATH_BACKUP = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdvertiseDiverse();
            }
        >(),
        .ADVERTISE_DIVERSE_PATH_MPATH = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueSyncAdvertiseDiverse();
            }
        >(),
        .ADVERTISE_INTERVAL = withCb<
            [](routing::bgp::NeighborAf& nbr, uint16_t&)
            {
                nbr.enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
            }
        >(),
        .ALLOWAS_IN = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::ALLOWAS);
            }
        >(),
        .ALLOWAS_IN_OCCURANCES = withCb<
            [](routing::bgp::NeighborAf& nbr, uint8_t*)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::ALLOWAS);
            }
        >(),
        .ORF_BOTH = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .ORF_RECEIVE = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .ORF_SEND = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .INHERIT_PEER_POLICY = withCb<
            [](routing::bgp::NeighborAf& nbr, std::string* name)
            {
                nbr.enqueueSyncPeerPolicyTemplate(name ? std::optional{*name} : std::nullopt);
            }
        >(),
        .MAXIMUM_PREFIX = withCb<
            [](routing::bgp::NeighborAf& nbr, uint32_t*)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
            }
        >(),
        .MAXIMUM_PREFIX_THRESHOLD = withCb<
            [](routing::bgp::NeighborAf& nbr, uint8_t*)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
            }
        >(),
        .MAXIMUM_PREFIX_RESTART = withCb<
            [](routing::bgp::NeighborAf& nbr, uint16_t*)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
            }
        >(),
        .MAXIMUM_PREFIX_WARNING_ONLY = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::MAX_PREFIX);
            }
        >(),
        .NEXT_HOP_SELF = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
            }
        >(),
        .NEXT_HOP_SELF_ALL = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
            }
        >(),
        .NEXT_HOP_UNCHANGED = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkAttr(routing::bgp::OutAttr::NEXT_HOP);
            }
        >(),
        .REMOVE_PRIVATE_AS = withCb<
            [](routing::bgp::NeighborAf& nbr, BgpRemovePrivateAs*)
            {
                nbr.enqueueMarkAttr(routing::bgp::OutAttr::AS_PATH);
            }
        >(),
        .ROUTE_REFLECTOR_CLIENT = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkAttr(routing::bgp::OutAttr::REFLECTION);
            }
        >(),
        .SEND_COMMUNITY = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                routing::bgp::OutAttrMask m;
                m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
                nbr.enqueueMarkAttrs(m);
            }
        >(),
        .SEND_COMMUNITY_BOTH = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                routing::bgp::OutAttrMask m;
                m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
                nbr.enqueueMarkAttrs(m);
            }
        >(),
        .SEND_COMMUNITY_EXTENDED = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                routing::bgp::OutAttrMask m;
                m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
                nbr.enqueueMarkAttrs(m);
            }
        >(),
        .SEND_COMMUNITY_STANDARD = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                routing::bgp::OutAttrMask m;
                m.set(static_cast<size_t>(routing::bgp::OutAttr::COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::EXT_COMMUNITIES));
                m.set(static_cast<size_t>(routing::bgp::OutAttr::LARGE_COMMUNITIES));
                nbr.enqueueMarkAttrs(m);
            }
        >(),
        .SEND_LABEL = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .SEND_LABEL_EXPLICIT_NULL = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .SOFT_RECONFIGURATION = withCb<
            [](routing::bgp::NeighborAf& nbr, bool&)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::SOFT_RECONFIG);
            }
        >(),
        .WEIGHT = withCb<
            [](routing::bgp::NeighborAf& nbr, uint16_t*)
            {
                nbr.enqueueMarkInbound(routing::bgp::InDirty::POLICY);
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::BgpNeighborSessionRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpNeighborSessionRegistry>() :] cb = {
        .DISABLE_CONNECTION_CHECK = withCb<
            [](routing::bgp::Neighbor& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .INHERIT_PEER_SESSION = withCb<
            [](routing::bgp::Neighbor& nbr, std::string* name)
            {
                nbr.enqueueSyncPeerSessionTemplate(name ? std::optional{*name} : std::nullopt);
            }
        >(),
        .LOCAL_AS = withCb<
            [](routing::bgp::Neighbor& nbr, BgpLocalAs*)
            {
                nbr.enqueueMarkAllOutbound(routing::bgp::OutAttr::AS_PATH);
            }
        >(),
        .PATH_ATTRIBUTE_DISCARD = withCb<
            [](routing::bgp::Neighbor& nbr, BgpPathAttribute&, bool)
            {
                nbr.enqueueBuildAttributeRanges();
            }
        >(),
        .PATH_ATTRIBUTE_TREAT_AS_WITHDRAW = withCb<
            [](routing::bgp::Neighbor& nbr, BgpPathAttribute&, bool)
            {
                nbr.enqueueBuildAttributeRanges();
            }
        >(),
        .PEER_GROUP = withCb<
            [](routing::bgp::Neighbor& nbr, std::string* name)
            {
                nbr.enqueueSyncPeerGroup(name ? std::optional{*name} : std::nullopt);
            }
        >(),
        .REMOTE_AS = withCb<
            [](routing::bgp::Neighbor& nbr, uint32_t* remoteAs)
            {
                nbr.enqueueSyncRemoteAs(remoteAs ? std::optional{*remoteAs} : std::nullopt);
            }
        >(),
        .SHUTDOWN = withCb<
            [](routing::bgp::Neighbor& nbr, bool& shutdown)
            {
                nbr.enqueueSyncShutdown(shutdown);
            }
        >(),
        .TRANSPORT_CONNECTION_MODE = withCb<
            [](routing::bgp::Neighbor& nbr, BgpConnectionMode*)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .TRANSPORT_MULTI_SESSION = withCb<
            [](routing::bgp::Neighbor& nbr, bool&)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
        .UPDATE_SOURCE = withCb<
            [](routing::bgp::Neighbor& nbr, interface::InterfaceKey*)
            {
                nbr.enqueueConnectionRestart();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::BgpAddressFamilyRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpAddressFamilyRegistry>() :] cb = {
        .AGGREGATE_ADDRESS = withCb<
            [](routing::bgp::AfInstanceBase& af, BgpAggregateAddress&, bool)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::AGGREGATE);
            }
        >(),
        .BGP_AGGREGATE_TIMER = withCb<
            [](routing::bgp::AfInstanceBase& af, uint16_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::AGGREGATE);
            }
        >(),
        .BGP_BEST_PATH_IGP_METRIC_IGNORE = withCb<
            [](routing::bgp::AfInstanceBase& af, bool&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::BEST_PATH);
            }
        >(),
        .DISTANCE_RANGE = withCb<
            [](routing::bgp::AfInstanceBase& af, BgpDistanceRange&, bool)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .DISTANCE_BGP_EXTERNAL = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .DISTANCE_BGP_INTERNAL = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .DISTANCE_BGP_LOCAL = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .DISTANCE_MBGP_EXTERNAL = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .DISTANCE_MBGP_INTERNAL = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .DISTANCE_MBGP_LOCAL = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::DISTANCE);
            }
        >(),
        .MAXIMUM_PATHS_EBGP = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::MAX_PATHS);
            }
        >(),
        .MAXIMUM_PATHS_IBGP = withCb<
            [](routing::bgp::AfInstanceBase& af, uint8_t&)
            {
                af.enqueueMarkAfDirty(routing::bgp::AfDirty::MAX_PATHS);
            }
        >(),
        .NETWORK = withCb<
            [](routing::bgp::AfInstanceBase& af, BgpNetwork&, bool)
            {
                af.enqueueSyncNetwork();
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::BgpRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpRegistry>() :] cb = {
        .AF_VRF = withCb<
            [](BgpProcess& p, config::BgpAfVrfRegistry* reg, const std::string& vrf)
            {
                if (reg)
                {
                    reg->context().set(&p);
                    reg->get<&config::BgpAfVrfRegistry::VRF>().set(vrf);
                }
            }
        >(),
        .BGP_ALWAYS_COMPARE_MED = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
            }
        >(),
        .BGP_BEST_PATH_COMPARE_ROUTER_ID = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
            }
        >(),
        .BGP_BEST_PATH_MED_MISSING_AS_WORST = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
            }
        >(),
        .BGP_CLIENT_TO_CLIENT_REFLECTION = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllOutbound(routing::bgp::OutAttr::REFLECTION);
            }
        >(),
        .BGP_CLUSTER_ID = withCb<
            [](BgpProcess& p, uint32_t*)
            {
                p.enqueueMarkAllOutbound(routing::bgp::OutAttr::REFLECTION);
            }
        >(),
        .BGP_CONFEDERATION_IDENTIFIER = withCb<
            [](BgpProcess& p, uint32_t*)
            {
                p.enqueueSyncConfederation();
            }
        >(),
        .BGP_CONFEDERATION_PEERS = withCb<
            [](BgpProcess& p, uint32_t&, bool)
            {
                p.enqueueSyncConfederation();
            }
        >(),
        .BGP_DETERMINISTIC_MED = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllAfDirty(routing::bgp::AfDirty::BEST_PATH);
            }
        >(),
        .BGP_ENFORCE_FIRST_AS = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllInbound(routing::bgp::InDirty::POLICY);
            }
        >(),
        .BGP_ROUTER_ID = withCb<
            [](BgpProcess& p, uint32_t*)
            {
                p.enqueueRestartAllSessions();
            }
        >(),
        .BGP_SUPPRESS_INACTIVE = withCb<
            [](BgpProcess& p, bool&)
            {
                p.enqueueMarkAllInbound(routing::bgp::InDirty::POLICY);
            }
        >(),
        .NEIGHBOR = withCb<
            [](routing::bgp::BgpProcess& p, config::BgpNeighborSessionRegistry* reg, const types::IPAddress& addr)
            {
                p.enqueueNeighbor(reg, addr);
            }
        >(),
        .PEER_GROUP = withCb<
            [](BgpProcess& p, config::BgpNeighborSessionRegistry* reg, const std::string& grp)
            {
                p.enqueueSyncPeerGroup(reg, grp);
            }
        >(),
    };
    return &cb;
}

template <>
const void* Registry<config::BgpAfVrfRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::BgpAfVrfRegistry>() :] cb = {
        .IPV4_UNICAST = withCb<
            [](BgpProcess& p, config::BgpAddressFamilyRegistry* reg)
            {
                p.enqueueAddressFamily({BGP_AFI_IPV4, BGP_SAFI_UNICAST}, reg, reg->resolveParent<config::BgpAfVrfRegistry>()->get<&config::BgpAfVrfRegistry::VRF>().load());
            }
        >(),
        .IPV6_UNICAST = withCb<
            [](BgpProcess& p, config::BgpAddressFamilyRegistry* reg)
            {
                p.enqueueAddressFamily({BGP_AFI_IPV6, BGP_SAFI_UNICAST}, reg, reg->resolveParent<config::BgpAfVrfRegistry>()->get<&config::BgpAfVrfRegistry::VRF>().load());
            }
        >(),
    };
    return &cb;
}

}
