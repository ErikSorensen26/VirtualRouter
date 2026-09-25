/**
 * @file ConfigTraits.hpp
 * @brief The maps from a config enum to the things generated alongside it.
 * @ingroup CONFIG
 *
 * A config enum is the name of a registry. Three separate things are generated
 * from that same name, and each needs its own way back:
 *
 *   ConfigRegistryOf<ENUM>    -> the ConfigRegistry type holding the fields
 *   HashConfigRegistry<ENUM>  -> the array of field-name hashes
 *   Entry<ENUM, FIELD>        -> the declared default, in ConfigDefaultTable.hpp
 *
 * DEFINE_CONFIG_REGISTRY emits all three from one FIELD_LIST, so they stay in step
 * by construction. They are declared here rather than in the builder because
 * ConfigRegistry.hpp needs them and the builder includes ConfigRegistry.hpp; putting
 * them in the builder would close that cycle.
 *
 * Each primary template is left undefined. A registry that has not been
 * converted to the X-macro form therefore fails to compile at the point of use
 * rather than resolving to an empty table that silently answers nothing -- with
 * hasConfigRegistryV and hasHashesV available for code that must tolerate the gap.
 */

#ifndef CONFIG_TRAITS_HPP
#define CONFIG_TRAITS_HPP

#include <type_traits>

#include "registry/config/ConfigMeta.hpp" // IWYU pragma: export -- Strip, DefType, tokenHash

namespace config
{
/// @brief Maps a config enum to its generated table of field-name hashes.
template <typename ENUM>
struct HashConfigRegistry;

/**
 * @brief Maps a config enum to the registry type that holds its fields.
 *
 * The two have always corresponded -- DEFINE_CONFIG_REGISTRY emits Arp beside
 * ArpRegistry -- but only as a naming convention that a macro could recover by
 * token pasting. Anything generating over a list of enums has no ## to reach
 * for, so the correspondence is written down here instead.
 *
 * Not every enum has one. PrefixListRegistry<P> is a template, one instantiation
 * per prefix family, so PrefixList names no single type and is deliberately left
 * unspecialized; check hasConfigRegistryV before naming it.
 */
template <typename ENUM>
struct ConfigRegistryOf;

/// @brief The registry type for a config enum; ill-formed unless hasConfigRegistryV.
template <typename ENUM>
using ConfigRegistryOfT = typename ConfigRegistryOf<ENUM>::type;

/// @brief True when a config enum maps to exactly one registry type.
template <typename ENUM, typename = void>
inline constexpr bool hasConfigRegistryV = false;

template <typename ENUM>
inline constexpr bool hasConfigRegistryV<ENUM, std::void_t<typename ConfigRegistryOf<ENUM>::type>> = true;
}

#endif // CONFIG_TRAITS_HPP
