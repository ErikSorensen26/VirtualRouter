// ConfigSerializerInstantiations.cpp

#include "registry/serializer/ConfigSerializer.hpp"
#include "registry/config/ConfigIncludes.hpp"

#define CONFIG_SERIALIZE_INSTANTIATE(NAME) \
    template void config::serializer::ConfigSerializer::serialize<config::NAME, config::NAME##Registry>( \
        config::NAME##Registry&);

CONFIG_SERIALIZE_INSTANTIATE(Arp)
CONFIG_SERIALIZE_INSTANTIATE(Vrf)
CONFIG_SERIALIZE_INSTANTIATE(StandardACE)
CONFIG_SERIALIZE_INSTANTIATE(StandardACL)
CONFIG_SERIALIZE_INSTANTIATE(ExtendedACE)
CONFIG_SERIALIZE_INSTANTIATE(ExtendedACL)
// PrefixList intentionally omitted -- see ConfigSerializerExtern.hpp's doc.
CONFIG_SERIALIZE_INSTANTIATE(NdpBase)
CONFIG_SERIALIZE_INSTANTIATE(NdpEntry)
CONFIG_SERIALIZE_INSTANTIATE(Ndp)
CONFIG_SERIALIZE_INSTANTIATE(RouteMapSequenceBase)
CONFIG_SERIALIZE_INSTANTIATE(RouteMapSequence)
CONFIG_SERIALIZE_INSTANTIATE(RouteMap)
CONFIG_SERIALIZE_INSTANTIATE(Global)
CONFIG_SERIALIZE_INSTANTIATE(Eigrp)
CONFIG_SERIALIZE_INSTANTIATE(EigrpNeighbor)
CONFIG_SERIALIZE_INSTANTIATE(EigrpNamed)
CONFIG_SERIALIZE_INSTANTIATE(EigrpInterface)
CONFIG_SERIALIZE_INSTANTIATE(BgpTransportBase)
CONFIG_SERIALIZE_INSTANTIATE(BgpAfBase)
CONFIG_SERIALIZE_INSTANTIATE(BgpNeighbor)
CONFIG_SERIALIZE_INSTANTIATE(BgpNeighborSession)
CONFIG_SERIALIZE_INSTANTIATE(BgpAddressFamily)
CONFIG_SERIALIZE_INSTANTIATE(BgpAfVrf)
CONFIG_SERIALIZE_INSTANTIATE(Bgp)
CONFIG_SERIALIZE_INSTANTIATE(Interface)
CONFIG_SERIALIZE_INSTANTIATE(OspfArea)
CONFIG_SERIALIZE_INSTANTIATE(OspfInterface)
CONFIG_SERIALIZE_INSTANTIATE(Ospf)

template void config::serializer::ConfigSerializer::serialize<
    config::PrefixList, config::PrefixListRegistry<types::IPv4Prefix>>(config::PrefixListRegistry<types::IPv4Prefix>&);
template void config::serializer::ConfigSerializer::serialize<
    config::PrefixList, config::PrefixListRegistry<types::IPv6Prefix>>(config::PrefixListRegistry<types::IPv6Prefix>&);

#undef CONFIG_SERIALIZE_INSTANTIATE
