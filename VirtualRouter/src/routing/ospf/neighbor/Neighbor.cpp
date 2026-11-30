// Neighbor.cpp

#include <random>

#include "Neighbor.h"
#include "ospf/database/LsaKey.hpp"
#include "ospf/interface/OspfInterfaceBase.h"
#include "ospf/interface/InterfaceTimers.h"
#include "ospf/transmission/PacketDispatcher.h"
#include "ospf/area/Area.h"
#include "interface/Interface.h"
#include "registry/config/router/OspfRegistry.h"
#include "ospf/OspfProcess.h"
#include "registry/show/stats/ospf/OspfShow.h"

namespace routing
{

static uint32_t generateInitialDDSequence()
{
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint32_t> dis(0, 0xFFFFFFFF);
    return dis(gen);
}

static uint16_t getMtu(bool isV6, ospf::OspfInterfaceBase& iface)
{
    if (iface.isVirtualLink()) return 0;

    auto* txIface = iface.getTransmitInterface();
    if (!txIface) return 0;
    return isV6 ? txIface->configs.ipv6.mtu.load(std::memory_order_relaxed)
                : txIface->configs.ipv4.mtu.load(std::memory_order_relaxed);
}

namespace ospf
{
Neighbor::Neighbor(OspfInterfaceBase& iface, InterfaceTimers& tmgr, uint32_t rid, types::IPAddress& neighborIp, bool unicast)
    : ipAddress(neighborIp),
      unicast(unicast),
      routerID(rid),
      mtu(getMtu(neighborIp.isIPv6(), iface)),
      currentSeq(generateInitialDDSequence()),
      rtr(iface, iface.getProcessConfigs()),
      iface(iface),
      tmgr(tmgr)
{
}

Neighbor::~Neighbor()
{
    tmgr.cancleInactiveTimer(*this);
    tmgr.cancelRetransmissionTimers(*this);
}


void Neighbor::resetDbExchange()
{
    currentSeq = generateInitialDDSequence();
    currentDbd = std::nullopt;
}

bool Neighbor::setState(Neighbor::State s)
{
    State oldState = getState();

    switch (s)
    {
        case State::DOWN:
        {
            // Cancel and clear retransmission state
            tmgr.cancelRetransmissionTimers(*this);
            rtr.lsus().clear();
            rtr.lsrs().clear();

            // Flush all LSAs originated by this neighbor from the area LSDB
            iface.flushNeighborLsas(*this);
            // The segment may no longer have a FULL DR, so rebuild this
            // interface's Router-LSA link (transit -> stub).
            iface.updateOriginations();
        }
        case State::ATTEMPT:
        case State::INIT:
            state = s;
            break;

        case State::TWOWAY:
        {
            state = s;
            
            auto ntype = iface.getNetworkType();
            if (ntype == config::OspfNetworkType::BROADCAST ||
                ntype == config::OspfNetworkType::NON_BROADCAST)
            {
                if (!isDr() && !isBdr())
                    break;
            }
            setState(Neighbor::State::EXSTART);
            break;
        }

        case State::EXSTART:
        {
            if (oldState != State::EXSTART)
            {
                tmgr.cancelLsrTimers(*this);
                rtr.lsrs().clear();
                state = s;
                iface.dispatcher.sendInitDbd(*this);
            }
            break;
        }

        case State::EXCHANGE:
        {
            if (oldState == State::EXSTART)
            {
                state = s;
                currentDbd = LsaKey{}; // Reset current LSA key
                if (getRole() == Role::MASTER)
                    iface.dispatcher.sendDbd(*this);
            }
            break;
        }

        case State::LOADING:
        {
            if (oldState == State::EXCHANGE)
            {
                state = s;
                // Database description is complete; a DBD retransmission
                // armed in ExStart/Exchange must not fire during Loading.
                tmgr.cancelDbdTimer(*this);
                if (!rtr.lsrs().getActive())
                {
                    // Nothing to request; go straight to FULL.
                    setState(Neighbor::State::FULL);
                }
                else
                {
                    iface.dispatcher.sendReliableLsr(*this, rtr.lsrs().getAll());
                }
            }
            break;
        }

        case State::FULL:
        {
            if (oldState == State::EXCHANGE || oldState == State::LOADING)
            {
                state = s;
                iface.setFloodReduction();
                if (iface.demandCircuit == OspfInterfaceBase::DcDecision::ENABLED)
                    tmgr.stopHello();
                // The interface's Router-LSA encoding depends on whether the
                // DR adjacency is FULL: before this point a broadcast segment
                // had no FULL DR and was advertised as a stub link. Rebuild it
                // now (and originate the Network-LSA when this router is DR),
                // or the LSA stays stub-only and SPF has no edge to walk.
                iface.updateOriginations();

                // FULL means the graph just gained a transit edge; make the
                // recompute explicit instead of relying on an originator
                // change detection that may see no body difference.
                iface.area.requestSpf();
            }
            break;
        }
    }

    return getState() != oldState;
}
}

} // namespace routing
