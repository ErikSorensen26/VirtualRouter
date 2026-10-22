// Egress.cpp

#include <stdexcept>
#include "Egress.h"
#include "EgressPacket.h"
#include "NullEgress.h"

namespace hardware::egress
{
EgressBase* create(interface::Interface* iface, const qos::egress::TxQueueOpts& opts)
{
    if (!iface) return nullptr;

    try
    {
        return new EgressPacket(*iface, opts);
    }
    catch (const std::exception&)
    {
        return new NullEgress(*iface, opts);
    }
}

} // namespace hardware::egress
