/**
 * @file ConfigSerializerExtern.hpp
 * @brief extern template declarations for ConfigSerializer::serialize, one per registry.
 * @ingroup CONFIG_SERIALIZER
 *
 * ConfigSerializer::serialize<ENUM, Registry> recurses into every registry
 * @ref config::CONFIG_ID_LIST names -- a container field's child, an owned-list
 * entry's child registry -- so any translation unit that instantiates it for
 * one registry transitively re-instantiates it, and everything it calls, for
 * every registry reachable from there. Included wherever ConfigSerializer.hpp
 * is, this tells the compiler each registry's instantiation is defined
 * elsewhere instead of emitting its own copy -- the same @c extern @c template
 * mechanism as any other explicit instantiation. The definitions live in each
 * registry's own .cpp: DEFINE_CONFIG_REGISTRY_INSTANTIATE emits one per
 * registry, and PrefixListRegistry.cpp writes PrefixList's two by hand.
 *
 * Generated from @ref config::CONFIG_ID_LIST by hand rather than by re-running
 * its macro: PrefixList is that list's one entry with no single concrete
 * registry type to name (PrefixListRegistry<P> is a template, one
 * instantiation per prefix family -- see ConfigTraits.hpp's hasConfigRegistryV
 * doc), which the mechanical `NAME##Registry` substitution every other entry
 * uses cannot express. Keep this list in sync with CONFIG_ID_LIST when a
 * registry is added or removed there.
 *
 * @see DEFINE_CONFIG_REGISTRY_INSTANTIATE in ConfigBuilder.hpp.
 */

#ifndef CONFIG_SERIALIZER_CONFIG_SERIALIZER_EXTERN_HPP
#define CONFIG_SERIALIZER_CONFIG_SERIALIZER_EXTERN_HPP

#include "registry/config/ConfigTable.hpp"
#include "registry/config/policy/PrefixListRegistry.hpp"
#include "IPAddress.h"

namespace config::serializer
{
class ConfigSerializer;
}

#define CONFIG_SERIALIZE_EXTERN(NAME) \
    extern template void config::serializer::ConfigSerializer::serialize<config::NAME, config::NAME##Registry>( \
        config::NAME##Registry&);

CONFIG_SERIALIZE_EXTERN(Arp)
CONFIG_SERIALIZE_EXTERN(Vrf)
CONFIG_SERIALIZE_EXTERN(StandardACE)
CONFIG_SERIALIZE_EXTERN(StandardACL)
CONFIG_SERIALIZE_EXTERN(ExtendedACE)
CONFIG_SERIALIZE_EXTERN(ExtendedACL)
// PrefixList intentionally omitted -- see file doc; declared by hand below.
CONFIG_SERIALIZE_EXTERN(NdpBase)
CONFIG_SERIALIZE_EXTERN(NdpEntry)
CONFIG_SERIALIZE_EXTERN(Ndp)
CONFIG_SERIALIZE_EXTERN(RouteMapSequenceBase)
CONFIG_SERIALIZE_EXTERN(RouteMapSequence)
CONFIG_SERIALIZE_EXTERN(RouteMap)
CONFIG_SERIALIZE_EXTERN(Global)
CONFIG_SERIALIZE_EXTERN(Eigrp)
CONFIG_SERIALIZE_EXTERN(EigrpNeighbor)
CONFIG_SERIALIZE_EXTERN(EigrpNamed)
CONFIG_SERIALIZE_EXTERN(EigrpInterface)
CONFIG_SERIALIZE_EXTERN(BgpTransportBase)
CONFIG_SERIALIZE_EXTERN(BgpAfBase)
CONFIG_SERIALIZE_EXTERN(BgpNeighbor)
CONFIG_SERIALIZE_EXTERN(BgpNeighborSession)
CONFIG_SERIALIZE_EXTERN(BgpAddressFamily)
CONFIG_SERIALIZE_EXTERN(BgpAfVrf)
CONFIG_SERIALIZE_EXTERN(Bgp)
CONFIG_SERIALIZE_EXTERN(Interface)
CONFIG_SERIALIZE_EXTERN(OspfArea)
CONFIG_SERIALIZE_EXTERN(OspfInterface)
CONFIG_SERIALIZE_EXTERN(Ospf)

extern template void config::serializer::ConfigSerializer::serialize<
    config::PrefixList, config::PrefixListRegistry<types::IPv4Prefix>>(config::PrefixListRegistry<types::IPv4Prefix>&);
extern template void config::serializer::ConfigSerializer::serialize<
    config::PrefixList, config::PrefixListRegistry<types::IPv6Prefix>>(config::PrefixListRegistry<types::IPv6Prefix>&);

#undef CONFIG_SERIALIZE_EXTERN

#endif // CONFIG_SERIALIZER_CONFIG_SERIALIZER_EXTERN_HPP
