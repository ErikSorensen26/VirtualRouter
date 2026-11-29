/**
 * @file OutputFilter.h
 * @brief The `| include|exclude|begin` suffix a command line can carry.
 * @ingroup CLI_RUNTIME
 */

#ifndef CLI_OUTPUT_FILTER_H
#define CLI_OUTPUT_FILTER_H

#include <string>

namespace cli
{
/// @brief A `| include|exclude|begin <regex>` suffix the line being run carried; the suffix is cut off the line before it is parsed.
struct OutputFilter
{
    enum class Mode { NONE, INCLUDE, EXCLUDE, BEGIN };
    Mode mode = Mode::NONE;
    std::string pattern;
};
}

#endif // CLI_OUTPUT_FILTER_H
