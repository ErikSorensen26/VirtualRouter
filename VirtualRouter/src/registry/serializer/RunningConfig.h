/**
 * @file RunningConfig.h
 * @brief Non-template entry point for rendering the running configuration.
 * @ingroup CONFIG_SERIALIZER
 */

#ifndef CONFIG_SERIALIZER_RUNNING_CONFIG_H
#define CONFIG_SERIALIZER_RUNNING_CONFIG_H

#include <string>

namespace config { class GlobalRegistry; }
namespace config::serializer { class CommandPathIndex; }

namespace config::serializer
{
/**
 * @brief Renders the running configuration as CLI text.
 *
 * A thin, non-template wrapper around @c ConfigSerializer::serialize<Global>, so a caller wanting the rendered
 * text does not need to include ConfigSerializer.hpp, construct a @c ConfigWriter, or name the template arguments
 * itself. The actual instantiation is defined once, in GlobalRegistry's own .cpp (DEFINE_CONFIG_REGISTRY_INSTANTIATE)
 * — see ConfigSerializerExtern.hpp's doc for why that keeps the real walk out of every translation unit that only
 * wants to call it.
 *
 * @param index  Built from the same command tree the live grammar uses, so a field serializes to the words that
 *               would actually set it.
 * @param global The registry to render.
 * @return The complete running config, as `write terminal` would print it.
 */
std::string renderRunningConfig(const CommandPathIndex& index, GlobalRegistry& global);
}

#endif // CONFIG_SERIALIZER_RUNNING_CONFIG_H
