/**
 * @file RunningConfig.h
 * @brief The entry point for rendering configuration as CLI text.
 * @ingroup CONFIG_SERIALIZER
 *
 * @defgroup CONFIG_SERIALIZER Configuration Serializer
 * @ingroup CONFIG
 * @brief Reconstructs CLI command text from live registry state (the "show running-config" direction).
 */

#ifndef CONFIG_SERIALIZER_RUNNING_CONFIG_H
#define CONFIG_SERIALIZER_RUNNING_CONFIG_H

#include <string>

namespace config::serializer { class CommandPathIndex; }

namespace config::serializer
{
/**
 * @brief Renders a registry, and everything under it, as CLI text.
 *
 * The walker is private to ConfigSerializer.cpp, which instantiates this for every registry in CONFIG_ID_LIST. The
 * router renders from GlobalRegistry; any other registry in the list renders on its own the same way.
 *
 * @param index    Built from the same command tree the live grammar uses, so a field serializes to the words that
 *                 would actually set it.
 * @param registry The registry to render.
 * @return Its configuration lines, as `write terminal` would print them.
 */
template <typename Registry>
std::string renderRunningConfig(const CommandPathIndex& index, Registry& registry);
}

#endif // CONFIG_SERIALIZER_RUNNING_CONFIG_H
