/**
 * @file Placeholders.hpp
 * @brief Stand-in types for configuration the grammar does not model yet.
 * @ingroup CONFIG
 */

#ifndef CONFIG_PLACEHOLDERS_HPP
#define CONFIG_PLACEHOLDERS_HPP

#include "registry/config/ConfigRegistry.hpp"
#include "registry/config/FieldAccessor.hpp"

namespace config
{
/// @brief Value type of a field whose shape is not modelled yet.
struct Incomplete {};

/// @brief A registry with no fields, for an owned-list child whose contents the grammar does not model yet.
struct EmptyRegistry : public Registry<EmptyRegistry>
{
};
}

#endif // CONFIG_PLACEHOLDERS_HPP
