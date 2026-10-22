/**
 * @file ConfigTable.hpp
 * @brief The registry id list and lookups over it that need no concrete registry type.
 * @ingroup CONFIG
 *
 * registryIdV<ENUM>/isRegisteredV<ENUM> only ever compare ENUM against other
 * registries' enum types (std::is_same_v) -- they never touch a field, a
 * hash table, or ENUM::COUNT, so a forward declaration (`enum class Global;`,
 * which CONFIG_ID_LIST's own CONFIG_FORWARD_DECLARE below provides) is enough
 * to answer them. Split out of ConfigFieldResolver.hpp so a caller wanting only a
 * registry's id -- TreeNavigator.hpp, matching a wrapper's ENUM back to its
 * slot -- does not have to pay for that header's real cost: including
 * ConfigFieldResolver.hpp pulls every concrete registry header via ConfigIncludes.hpp
 * (needed by registrySlotsV, REGISTRY_FIELD_HASH and the field-visitor
 * functions, which all need ENUM::COUNT or a field's type), which alone
 * measures several seconds and several hundred MB from cold -- see
 * ConfigFieldHash.h for the same problem solved for one specific value.
 *
 * ConfigFieldResolver.hpp includes this rather than duplicating it, so the two stay
 * one definition; CONFIG_ID_LIST itself still lives here since RegistryEntries
 * is defined from it and nothing here needs the concrete headers to do that.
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
    X(OspfInterface) \
    X(Ospf)

namespace config
{
/// @brief One registry's enum type paired with the hash of its name; one row of @ref RegistryEntries.
template <typename T, uint32_t H>
struct RegistryIdEntry
{
    using type = T;
    static constexpr uint32_t hash = H;
};

/// @brief A type list of RegistryIdEntry, whose order fixes every registry id.
template <typename... Ts>
struct RegistryIdList {};

#define CONFIG_FORWARD_DECLARE(X) enum class X;
CONFIG_ID_LIST(CONFIG_FORWARD_DECLARE)

#define CONFIG_ID_ENTRY(ENUM) \
    , RegistryIdEntry<ENUM, utils::tokenHash(#ENUM)>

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
template <typename ENUM, typename... Ts>
constexpr uint16_t indexOf(RegistryIdList<Ts...>)
{
    uint16_t i = 0;
    uint16_t found = static_cast<uint16_t>(sizeof...(Ts));
    ((std::is_same_v<ENUM, typename Ts::type> ? found = i : i++), ...);
    return found;
}

template <typename ENUM>
inline constexpr uint16_t registryIdV = indexOf<ENUM>(RegistryEntries{});

template <typename ENUM>
inline constexpr bool isRegisteredV = registryIdV<ENUM> < registryCount;

/// @brief Sentinel for a name that does not resolve to a registry or field.
inline constexpr uint16_t NOT_FOUND = 0xFFFFu;
}

#endif // CONFIG_TABLE_HPP
