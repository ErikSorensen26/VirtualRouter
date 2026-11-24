/**
 * @file Dotted.hpp
 * @brief Small spellings the protocol stats share: dotted-quad ids and the default VRF's name.
 * @ingroup SHOW
 */

#ifndef SHOW_DOTTED_HPP
#define SHOW_DOTTED_HPP

#include <cstdint>
#include <string>

namespace show
{
/// @brief A router id, area id or similar 32-bit id in dotted-quad form; 0 prints as "0.0.0.0".
inline std::string dotted(uint32_t v)
{
    return std::to_string(v >> 24) + "." + std::to_string((v >> 16) & 0xFF) + "." + std::to_string((v >> 8) & 0xFF) + "." +
           std::to_string(v & 0xFF);
}

/// @brief A VRF's name as a show prints it: the default VRF is stored as "" and printed as "default".
inline std::string vrfLabel(const std::string& name)
{
    return name.empty() ? "default" : name;
}
}

#endif // SHOW_DOTTED_HPP
