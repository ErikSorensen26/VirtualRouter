/**
 * @file ConfigTraits.hpp
 * @brief The maps from a config enum to the things generated alongside it.
 * @ingroup CONFIG
 */

#ifndef CONFIG_TRAITS_HPP
#define CONFIG_TRAITS_HPP

#include <type_traits>
#include <concepts>

#include "registry/config/ConfigMeta.hpp" // IWYU pragma: export -- Strip, DefType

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

/**
 * @brief Empty base tag that identifies a type as a `ConfigRegistry` specialization.
 *
 * All `ConfigRegistry<Base, ENUM, Fields>` instances inherit from this struct so that
 * the `IsConfigRegistry` concept can detect them without depending on the full
 * template parameter list.
 */
struct ConfigRegistryFlag {};

template <typename T, typename ENUM, typename Fields>
class ConfigRegistry;

template <typename ...Field>
struct FieldTuple;

/// @brief True for any ConfigRegistry specialization, detected through ConfigRegistryFlag.
template <typename T>
concept IsConfigRegistry =
    std::derived_from<T, ConfigRegistryFlag>;

/// @brief True when T is itself the ENUM/Fields that make up a ConfigRegistry<T, ENUM, Fields...>, i.e. T wraps its own registry.
template <typename T>
concept IsConfigRegistryWrapper =
    requires(T& object) {
        []<typename ENUM, typename... Fields>
        (ConfigRegistry<T, ENUM, Fields...>&) {}(object);
    };

/// @brief True for any FieldTuple specialization, so a registry's declared field list can be recognized generically.
template <typename T>
concept IsFieldTuple =
    requires(T* obj) { []<typename... Fields>(FieldTuple<Fields...>*){}(obj); };
}

#endif // CONFIG_TRAITS_HPP
