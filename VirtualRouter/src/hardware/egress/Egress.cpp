// Egress.cpp

#include <stdexcept>
#include "Egress.h"
#include "EgressPacket.h"
#include "EgressSend.h"
#include "NullEgress.h"

namespace hardware::egress
{
EgressBase* create(interface::Interface* iface, const qos::egress::TxQueueOpts& opts)
{
    if (!iface) return nullptr;

    try
    {
        // EgressPacket (PACKET_TX_RING) is consumed in ring order by the kernel, so a slot parked in the ARP/NDP queue or cancelled stalls every later frame
        // return new EgressPacket(*iface, opts);
        return new EgressSend(*iface, opts);
    }
    catch (const std::exception&)
    {
        return new NullEgress(*iface, opts);
    }
}

} // namespace hardware::egress
