// EigrpTypes.cpp

#include <EnumBitMap.hpp>

#include "EigrpTypes.hpp"
#include "registry/components/router/EigrpRegistry.h"
#include "registry/FieldAccessor.hpp"

namespace routing::eigrp
{
KValue getKValues(const config::EigrpRegistry& configs)
{
    auto weights = configs.get<config::Eigrp::WEIGHTS>().load();
    return KValue(
        std::get<0>(weights), std::get<1>(weights), std::get<2>(weights),
        std::get<3>(weights), std::get<4>(weights), std::get<5>(weights)
    );
}

StubConfig getStubConfig(const config::EigrpRegistry& configs)
{
    StubConfig s;
    auto stubField = configs.get<config::Eigrp::STUB>();
    s.isStub = stubField.hasValue();
    if (s.isStub) {
        types::EnumBitMap<config::EigrpStub> bm(stubField.load());
        s.advertiseConnected     = bm.test(config::EigrpStub::CONNECTED);
        s.advertiseStatic        = bm.test(config::EigrpStub::STATIC);
        s.advertiseSummary       = bm.test(config::EigrpStub::SUMMARY);
        s.advertiseRedistributed = bm.test(config::EigrpStub::REDISTRIBUTED);
        s.receiveOnly            = bm.test(config::EigrpStub::RECEIVE_ONLY);
    }
    auto leakMap = configs.get<config::Eigrp::STUB_LEAK_MAP>();
    s.advertiseLeakMap = leakMap.hasValue();
    return s;
}
} // namespace routing::eigrp
