/**
 * @file ConfigMeta.hpp
 * @brief Small type and string utilities the config layer builds on.
 * @ingroup CONFIG
 *
 * Nothing here knows what a registry is. It is separated out because these are
 * used from every layer -- field kinds, accessors, the tree generator -- and
 * threading them through a header about defaults or traits made those headers
 * look like they owned concepts they do not.
 */

#ifndef CONFIG_META_HPP
#define CONFIG_META_HPP

#include "registry/RegistryHash.hpp"

namespace config
{
/**
 * @brief Peels pointers, references and const off a field type.
 *
 * A field is declared with the type the user thinks in -- `uint16_t`, `IPPrefix&`,
 * `const std::string` -- but the registry stores a plain value. This recovers
 * that value type, and recurses so combinations like `const T*` land on T.
 */
template <typename T>
struct Strip
{
    using type = T;
};

template <typename T>
struct Strip<T*>
{
    using type = typename Strip<T>::type;
};

template <typename T>
struct Strip<T&>
{
    using type = typename Strip<T>::type;
};

template <typename T>
struct Strip<T&&>
{
    using type = typename Strip<T>::type;
};

template <typename T>
struct Strip<const T>
{
    using type = typename Strip<T>::type;
};

/// @brief The value type a field actually stores.
template <typename T>
using DefType = typename Strip<T>::type;
}

#endif // CONFIG_META_HPP
