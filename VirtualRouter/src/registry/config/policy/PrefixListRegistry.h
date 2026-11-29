/**
 * @file PrefixListRegistry.h
 * @brief Prefix-list configuration schema (permit/deny ordered prefix entries).
 * @ingroup CONFIG_POLICY
 */

#ifndef PREFIX_LIST_REGISTRY_HPP
#define PREFIX_LIST_REGISTRY_HPP

#include <string>
#include <tuple>

#include "types/IPAddress.h"

#include "registry/config/ConfigTypes.hpp"
#include "registry/config/ConfigRegistry.hpp"
#include "registry/config/RegistryIds.hpp"

namespace config
{
/**
 * @brief Registry slot for one named prefix-list (IPv4 or IPv6).
 * @ingroup CONFIG_POLICY
 *
 * Each entry tuple is `(sequence, prefix, ge, le)` where `ge`/`le` constrain
 * the matched prefix length range relative to the base prefix.
 *
 * PrefixListRegistry is itself a template (on the prefix family), unlike every
 * other registry, so its fields are not reflected into the grammar's id list:
 * field members only, no `using sub` and no constructors of its own.
 *
 * @tparam P  Prefix type — either `types::IPv4Prefix` or `types::IPv6Prefix`.
 */
template <types::IsIPPrefix P>
struct PrefixListRegistry : Registry<PrefixListRegistry<P>>
{
    ValueField<std::string> DESCRIPTION; ///< Human-readable description of this prefix-list.
    ListField<std::tuple<uint32_t, IgnoreCompare<P>, IgnoreCompare<uint8_t>, IgnoreCompare<uint8_t>>> PERMIT; ///< Ordered permit entries: (seq, prefix, ge, le).
    ListField<std::tuple<uint32_t, IgnoreCompare<P>, IgnoreCompare<uint8_t>, IgnoreCompare<uint8_t>>> DENY; ///< Ordered deny entries: (seq, prefix, ge, le).
};

/**
 * @brief Every prefix family shares PrefixList's id and slots.
 *
 * CONFIG_ID_LIST carries @ref PrefixListSlot in PrefixList's place, since the
 * registry itself is a template; this is where its instantiations resolve back
 * to that one entry.
 */
template <types::IsIPPrefix P>
inline constexpr uint16_t registryIdV<PrefixListRegistry<P>> = registryIdV<PrefixListSlot>;
}

#endif // PREFIX_LIST_REGISTRY_HPP
