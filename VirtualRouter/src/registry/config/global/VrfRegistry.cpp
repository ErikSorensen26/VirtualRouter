// VrfRegistry.cpp

#include "VrfRegistry.h"
#include "registry/serializer/ConfigSerializer.hpp"

DEFINE_CONFIG_REGISTRY_INSTANTIATE(Vrf, VRF_FIELD_LIST);

#include <VirtualRouter.h>
#include <Global.h>

DEFINE_CONFIG_APPLIER(Vrf, ROUTER_OSPF, v, o, id)
{
    if (core::VirtualRouter* vrf = Context::cast<core::VirtualRouter*>(v); vrf)
    {
        if (o)
            vrf->addOspf(*o, id);
        else
            vrf->removeOspf(id);
    }
}
