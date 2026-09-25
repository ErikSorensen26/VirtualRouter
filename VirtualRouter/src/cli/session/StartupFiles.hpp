/**
 * TODO add doxy comment
 */

#ifndef STARTUP_FILES_HPP
#define STARTUP_FILES_HPP

#include <string>

#define HW_CONFIG_FILE "./configs/Configs.json"
#define ROUTER_CONFIG_FILE "./dir/configs.json"

namespace cli
{
struct StartupFiles
{
    std::string startupFile = ROUTER_CONFIG_FILE;
    std::string routerConfigFile = ROUTER_CONFIG_FILE;
    std::string hwConfigFile = HW_CONFIG_FILE;
};
}

#endif // STARTUP_FILES_HPP
