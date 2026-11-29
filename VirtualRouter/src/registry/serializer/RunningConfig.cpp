// RunningConfig.cpp

#include "registry/serializer/RunningConfig.h"

#include "registry/serializer/ConfigSerializer.hpp"
#include "registry/serializer/ConfigWriter.hpp"
#include "registry/config/global/GlobalRegistry.h"

namespace config::serializer
{
std::string renderRunningConfig(const CommandPathIndex& index, GlobalRegistry& global)
{
    ConfigWriter writer;
    ConfigSerializer serializer(index, writer);
    serializer.serialize<config::GlobalRegistry>(global);
    return writer.take();
}
}
