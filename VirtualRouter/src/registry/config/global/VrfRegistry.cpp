// VrfRegistry.cpp

#include "registry/config/global/VrfRegistry.h"

#include "core/VirtualRouter.h"
#include "core/Global.h"

namespace config
{
consteval { config::defineHooks<config::VrfRegistry>(); }

template <>
const void* Registry<config::VrfRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::VrfRegistry>() :] cb = {
        .ROUTER_OSPF = withCb<
            [](core::VirtualRouter& vrf, config::OspfRegistry* o, const uint16_t& id)
            {
                if (o)
                    vrf.addOspf(*o, id);
                else
                    vrf.removeOspf(id);
            }
        >(),
    };
    return &cb;
}

}
