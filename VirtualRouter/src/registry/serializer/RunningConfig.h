/**
 * @file RunningConfig.h
 * @brief Non-template entry point for rendering the running configuration.
 * @ingroup CONFIG_SERIALIZER
 *
 * A thin, non-template wrapper around @c ConfigSerializer::serialize<Global>,
 * so a caller wanting the rendered text does not need to include
 * ConfigSerializer.hpp, construct a @c ConfigWriter, or name the template
 * arguments itself. Each registry's instantiation is defined once, in that
 * registry's own .cpp (DEFINE_CONFIG_REGISTRY_INSTANTIATE) -- see
 * ConfigSerializerExtern.hpp's doc for why that keeps the actual walk out of
 * every translation unit that only wants to call it.
 */

#ifndef CONFIG_SERIALIZER_RUNNING_CONFIG_H
#define CONFIG_SERIALIZER_RUNNING_CONFIG_H

#include <string>

namespace config { class GlobalRegistry; }
namespace config::serializer { class CommandPathIndex; }

namespace config::serializer
{
/// @brief Renders @p global as CLI text via @ref ConfigSerializer, indexed against @p index.
std::string renderRunningConfig(const CommandPathIndex& index, GlobalRegistry& global);
}

#endif // CONFIG_SERIALIZER_RUNNING_CONFIG_H
