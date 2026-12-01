// Egress.cpp

#include <stdexcept>
#include "Egress.h"
#include "EgressSend.h"
#include "NullEgress.h"

namespace hardware::egress
{
EgressBase* create(interface::Interface* iface, const qos::egress::TxQueueOpts& opts)
{
    if (!iface) return nullptr;

    try
    {
        // Not EgressPacket: the kernel drains its TX ring in order, so one held or cancelled slot stalls every later frame.
        return new EgressSend(*iface, opts);
    }
    catch (const std::exception&)
    {
        return new NullEgress(*iface, opts);
    }
}

} // namespace hardware::egress
