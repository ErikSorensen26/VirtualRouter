/**
 * @file ConfigTraits.hpp
 * @brief The registry type's own traits: its field-name hashes, and what makes it a registry.
 * @ingroup CONFIG
 */

#ifndef CONFIG_TRAITS_HPP
#define CONFIG_TRAITS_HPP

#include <type_traits>
#include <concepts>

#include "registry/config/ConfigMeta.hpp" // IWYU pragma: export -- Strip, DefType
#include "registry/config/Reflection.hpp" // IWYU pragma: export -- refl::makeHashes

namespace config
{
/// @brief Maps a registry type to its table of field-name hashes; no `hashes` for anything else.
template <typename RegistryT>
struct HashConfigRegistry;

/**
 * @brief Empty base tag that identifies a type as a registry.
 */
struct ConfigRegistryFlag {};

/**
 * @brief Every registry struct derives from @ref Registry, so its hashes are its fields' names.
 *
 * A registry is complete whenever this is instantiated for one -- the concrete
 * registry headers are what a field lookup runs from -- which is what
 * `std::derived_from` needs to answer.
 */
template <typename RegistryT>
    requires std::derived_from<RegistryT, ConfigRegistryFlag>
struct HashConfigRegistry<RegistryT>
{
    static constexpr auto hashes = refl::makeHashes<RegistryT>();
};

/// @brief True for any Registry specialization, detected through ConfigRegistryFlag.
template <typename T>
concept IsConfigRegistry =
    std::derived_from<T, ConfigRegistryFlag>;

template <typename Base>
class Registry;

/**
 * @brief True when T is itself the struct a registry is built from.
 *
 * The counterpart of @ref IsConfigRegistry: this is the name users write
 * (`BgpRegistry`), that is the base it derives from. Anything taking a registry
 * by value wants this one, since passing the base would slice it.
 */
template <typename T>
concept IsConfigRegistryWrapper =
    requires(T& object) {
        []<typename B>(Registry<B>&) {}(object);
    };

/**
 * @brief True when @p T is a registry that holds a field table.
 *
 * Every registry struct deriving from config::Registry is one. PrefixList is the
 * exception: its registry is a template over the prefix family, so the id list
 * carries {@ref PrefixListSlot} in its place -- it reserves slots and is nameable
 * from the grammar, but resolves no field.
 */
template <typename T, typename = void>
inline constexpr bool hasFieldsV = false;

template <typename T>
inline constexpr bool hasFieldsV<T, std::void_t<typename T::sub>> = true;
}

#endif // CONFIG_TRAITS_HPP
