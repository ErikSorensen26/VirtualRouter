// AddressFamilyFactory.cpp

#include <memory>
#include <variant>

#include "bgp/af/AddressFamily.hpp"
#include "bgp/af/AddressFamilyInstance.h"
#include "bgp/BgpScope.h"

namespace routing::bgp
{
AfInstanceBase* makeAddressFamilyInstance(const AfiSafi& af,
                                          config::BgpAddressFamilyRegistry& cfgs,
                                          BgpScope& scope)
{
    // std::unique_ptr<AfInstanceBase> instance;
    AfInstanceBase* instance = nullptr;
    [&]<typename... Ts>(std::variant<Ts...>*) {
        (([&] {
            if (af == Ts::afi)
                // instance = std::make_unique<typename AddressFamily<Ts::afi>::type>(cfgs, scope, af);
                instance = new typename AddressFamily<Ts::afi>::type(cfgs, scope, af);
        }()), ...);
    }((Nlri*)nullptr);
    return instance;
}
} // namespace routing::bgp
