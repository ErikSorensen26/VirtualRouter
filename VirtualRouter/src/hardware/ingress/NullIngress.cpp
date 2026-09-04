// NullIngress.cpp

#include "NullIngress.h"

namespace hardware::ingress
{

NullIngress::NullIngress(interface::Interface& iface, const qos::ingress::RxQueueOpts& opts)
    : IngressBase(iface, opts)
{}

bool NullIngress::pollFrame(FrameView&)
{
    return false;
}

void NullIngress::waitEvent()
{
    std::unique_lock lock(mu);
    cv.wait(lock, [this] { return stopping; });
}

void NullIngress::returnToDevice(uint32_t)
{}

void NullIngress::stopRx()
{
    {
        std::lock_guard lock(mu);
        stopping = true;
    }
    cv.notify_all();
}

} // namespace hardware::ingress
