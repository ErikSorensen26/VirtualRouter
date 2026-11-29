/**
 * @file ConfigTable.hpp
 * @brief The registry id list and lookups over it that need no concrete registry type.
 * @ingroup CONFIG
 */

#ifndef CONFIG_TABLE_HPP
#define CONFIG_TABLE_HPP

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "utils/TokenHash.hpp"

#define CONFIG_TAIL(first, ...) __VA_ARGS__
#define CONFIG_STRIP_LEADING_COMMA(...) CONFIG_TAIL(__VA_ARGS__)

#define CONFIG_ID_LIST(X) \
    X(Arp, ArpRegistry) \
    X(Vrf, VrfRegistry) \
    X(StandardACE, StandardACERegistry) \
    X(StandardACL, StandardACLRegistry) \
    X(ExtendedACE, ExtendedACERegistry) \
    X(ExtendedACL, ExtendedACLRegistry) \
    X(PrefixList, PrefixListSlot) \
    X(NdpBase, NdpBaseRegistry) \
    X(NdpEntry, NdpEntryRegistry) \
    X(Ndp, NdpRegistry) \
    X(RouteMapSequenceBase, RouteMapSequenceBaseRegistry) \
    X(RouteMapSequence, RouteMapSequenceRegistry) \
    X(RouteMap, RouteMapRegistry) \
    X(Global, GlobalRegistry) \
    X(Eigrp, EigrpRegistry) \
    X(EigrpNeighbor, EigrpNeighborRegistry) \
    X(EigrpNamed, EigrpNamedRegistry) \
    X(EigrpInterface, EigrpInterfaceRegistry) \
    X(BgpTransportBase, BgpTransportBaseRegistry) \
    X(BgpAfBase, BgpAfBaseRegistry) \
    X(BgpNeighbor, BgpNeighborRegistry) \
    X(BgpNeighborSession, BgpNeighborSessionRegistry) \
    X(BgpAddressFamily, BgpAddressFamilyRegistry) \
    X(BgpAfVrf, BgpAfVrfRegistry) \
    X(Bgp, BgpRegistry) \
    X(Interface, InterfaceRegistry) \
    X(OspfArea, OspfAreaRegistry) \
    X(OspfInterface, OspfInterfaceRegistry) \
    X(Ospf, OspfRegistry) \
    X(OspfGlobalInterface, OspfGlobalInterfaceRegistry)

namespace config
{
/**
 * @brief Identity of the hand-written, per-family PrefixListRegistry<P>.
 *
 * The only registry with no single type to name: its slots are fixed (the field
 * list is the same three fields for every prefix family), so it reserves them
 * here and resolves no fields of its own.
 */
struct PrefixListSlot
{
    static constexpr std::size_t slots = 3;
};

/// @brief One registry's type paired with the hash of its grammar name; one row of @ref RegistryEntries.
template <typename T, uint32_t H>
struct RegistryIdEntry
{
    using type = T;
    static constexpr uint32_t hash = H;
};

/// @brief A type list of RegistryIdEntry, whose order fixes every registry id.
template <typename... Ts>
struct RegistryIdList {};

#define CONFIG_FORWARD_DECLARE(NAME, TYPE) struct TYPE;
CONFIG_ID_LIST(CONFIG_FORWARD_DECLARE)

#define CONFIG_ID_ENTRY(NAME, TYPE) \
    , RegistryIdEntry<TYPE, utils::tokenHash(#NAME)>

using RegistryEntries = RegistryIdList<
    CONFIG_STRIP_LEADING_COMMA(CONFIG_ID_LIST(CONFIG_ID_ENTRY))
>;

/// @brief Calls @p f once per registry entry, as `f.template operator()<Ts>()`, in list order.
template <typename... Ts, typename F>
constexpr void forEachRegistryId(RegistryIdList<Ts...>, F&& f)
{
    (f.template operator()<Ts>(), ...);
}

/// @brief Number of registries in the list; also the RegistryEntry row count.
template <typename... Ts>
constexpr std::size_t listSize(RegistryIdList<Ts...>) { return sizeof...(Ts); }

inline constexpr std::size_t registryCount = listSize(RegistryEntries{});

/**
 * @brief A registry's id is its position in the list. Searched rather than stored, so
 * adding a registry needs no number written anywhere; a type that is not in the
 * list is a compile error, which is the intent.
 */
template <typename RegistryT, typename... Ts>
constexpr uint16_t indexOf(RegistryIdList<Ts...>)
{
    uint16_t i = 0;
    uint16_t found = static_cast<uint16_t>(sizeof...(Ts));
    ((std::is_same_v<RegistryT, typename Ts::type> ? found = i : i++), ...);
    return found;
}

template <typename RegistryT>
inline constexpr uint16_t registryIdV = indexOf<RegistryT>(RegistryEntries{});

template <typename RegistryT>
inline constexpr bool isRegisteredV = registryIdV<RegistryT> < registryCount;

/// @brief Sentinel for a name that does not resolve to a registry or field.
inline constexpr uint16_t NOT_FOUND = 0xFFFFu;
}

#endif // CONFIG_TABLE_HPP
