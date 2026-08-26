// RegistryTable.hpp

#ifndef REGISTRY_TABLE_HPP
#define REGISTRY_TABLE_HPP

#define CONFIG_ID_LIST(X) \
    X(Arp) \
    X(Vrf) \
    X(StandardACE) \
    X(StandardACL) \
    X(ExtendedACE) \
    X(ExtendedACL) \
    X(PrefixList) \
    X(NdpBase) \
    X(NdpEntry) \
    X(Ndp) \
    X(RouteMapSequenceBase) \
    X(RouteMapSequence) \
    X(RouteMap) \
    X(Global) \
    X(Eigrp) \
    X(EigrpNeighbor) \
    X(EigrpNamed) \
    X(EigrpInterface) \
    X(BgpTransportBase) \
    X(BgpAfBase) \
    X(BgpNeighbor) \
    X(BgpNeighborSession) \
    X(BgpAddressFamily) \
    X(BgpAfVrf) \
    X(Bgp) \
    X(Interface) \
    X(OspfArea) \
    X(OspfIPsec) \
    X(OspfInterface) \
    X(Ospf)

#endif // REGISTRY_TABLE_HPP
