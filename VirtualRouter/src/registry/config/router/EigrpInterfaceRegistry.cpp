// EigrpInterfaceRegistry.cpp

#include "registry/config/router/EigrpInterfaceRegistry.h"

#include "routing/eigrp/interface/EigrpInterface.h"

namespace config
{
consteval { config::defineHooks<config::EigrpInterfaceRegistry>(); }

template <>
const void* Registry<config::EigrpInterfaceRegistry>::callbacksBlob()
{
    static const typename [: config::hooksOf<^^config::EigrpInterfaceRegistry>() :] cb = {
        .PASSIVE_INTERFACE = withCb<
            [](routing::eigrp::EigrpInterface& iface, bool& p)
            {
                iface.enqueueSetPassive(p);
            }
        >(),
        .SHUTDOWN = withCb<
            [](routing::eigrp::EigrpInterface& iface, bool& shut)
            {
                iface.enqueueSetShutdown(shut);
            }
        >(),
        .SUMMARY_ADDRESS = withCb<
            [](routing::eigrp::EigrpInterface& iface, EigrpSummaryAddress& sum, bool add)
            {
                iface.enqueueSetSummary(sum.prefix, sum.leakMap, add);
            }
        >(),
    };
    return &cb;
}
}
