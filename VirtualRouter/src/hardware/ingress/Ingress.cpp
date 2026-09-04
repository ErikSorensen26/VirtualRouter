// Ingress.cpp

#include <stdexcept>
#include "Ingress.h"
#include "IngressXdp.h"
#include "IngressPacket.h"
#include "NullIngress.h"

namespace hardware::ingress
{

IngressBase* create(interface::Interface* iface, const qos::ingress::RxQueueOpts& opts)
{
    if (!iface) return nullptr;

    /*try
    {
        return new IngressXdp(*iface, opts);
    }
    catch (const std::exception&)*/
    {
        try
        {
            return new IngressPacket(*iface, opts);
        }
        catch (const std::exception&)
        {
            return new NullIngress(*iface, opts);
        }
    }
}

} // namespace hardware::ingress
