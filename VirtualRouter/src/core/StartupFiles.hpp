/**
 * @file StartupFiles.hpp
 * @brief Paths the router reads its boot-time configuration from.
 * @ingroup CORE
 */

#ifndef STARTUP_FILES_HPP
#define STARTUP_FILES_HPP

#include <string>

#define HW_CONFIG_FILE "./configs/Configs.json"
#define ROUTER_CONFIG_FILE "./dir/configs.json"

namespace core
{
/**
 * @brief Filesystem paths for the router's own config and hardware inventory.
 * @ingroup CORE
 *
 * @note startupFile and routerConfigFile default to the same path but are
 * read/written by different code: startupFile is what ConfigLoader loads at
 * boot, routerConfigFile is what `write memory`/`erase` act on (see
 * PrivilegedActions.cpp). Both can be pointed at different files via the
 * `-c`/`-s` CLI flags in main.cpp.
 */
struct StartupFiles
{
    std::string startupFile = ROUTER_CONFIG_FILE;     ///< Config loaded at boot by ConfigLoader.
    std::string routerConfigFile = ROUTER_CONFIG_FILE; ///< Config path written/erased by the `write memory`/`erase` CLI commands.
    std::string hwConfigFile = HW_CONFIG_FILE;         ///< Hardware/interface inventory read by HardwareManager::addHardware.
};
} // namespace core

#endif // STARTUP_FILES_HPP
