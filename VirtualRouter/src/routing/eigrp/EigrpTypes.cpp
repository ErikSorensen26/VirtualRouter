// EigrpTypes.cpp

#include <EnumBitMap.hpp>

#include "EigrpTypes.h"
#include "registry/config/router/EigrpRegistry.h"
#include "registry/config/FieldAccessor.hpp"

namespace routing::eigrp
{
KValue getKValues(const config::EigrpRegistry& configs)
{
    auto weights = configs.get<&config::EigrpRegistry::WEIGHTS>().load();
    return KValue(
        weights.w1, weights.w2, weights.w3,
        weights.w4, weights.w5, weights.w6
    );
}

StubConfig getStubConfig(const config::EigrpRegistry& configs)
{
    StubConfig s;
    auto stubField = configs.get<&config::EigrpRegistry::STUB>();
    s.isStub = stubField.hasValue();
    if (s.isStub) {
        types::EnumBitMap<config::EigrpStub> bm(stubField.load());
        s.advertiseConnected     = bm.test(config::EigrpStub::CONNECTED);
        s.advertiseStatic        = bm.test(config::EigrpStub::STATIC);
        s.advertiseSummary       = bm.test(config::EigrpStub::SUMMARY);
        s.advertiseRedistributed = bm.test(config::EigrpStub::REDISTRIBUTED);
        s.receiveOnly            = bm.test(config::EigrpStub::RECEIVE_ONLY);
    }
    auto leakMap = configs.get<&config::EigrpRegistry::STUB_LEAK_MAP>();
    s.advertiseLeakMap = leakMap.hasValue();
    return s;
}
} // namespace routing::eigrp
