// EigrpNeighborShow.cpp

#include "registry/show/stats/eigrp/EigrpNeighborShow.h"

#include "routing/eigrp/interface/EigrpInterface.h"
#include "routing/eigrp/rtp/Neighbor.h"

namespace show::eigrp
{
types::IPAddress Neighbor::neighbor_address() const { return owner.ipAddress; }
interface::InterfaceKey Neighbor::neighbor_interface() const { return owner.getIface().interfaceKey; }
uint32_t Neighbor::neighbor_hold() const { return owner.holdTime.load(std::memory_order_relaxed); }
uint32_t Neighbor::neighbor_srtt() const { return static_cast<uint32_t>(owner.srtt.load(std::memory_order_relaxed) * 1000.0); }
uint32_t Neighbor::neighbor_rto() const { return static_cast<uint32_t>(owner.rto.load(std::memory_order_relaxed) * 1000.0); }
uint32_t Neighbor::neighbor_queue_count() const { return static_cast<uint32_t>(owner.reliableQueue.size()); }
uint32_t Neighbor::neighbor_sequence() const { return owner.lastSeqRecv.load(std::memory_order_relaxed); }
}
