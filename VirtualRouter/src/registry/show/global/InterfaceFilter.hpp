/**
 * @file InterfaceFilter.hpp
 * @brief Narrows an interface or ARP show to the interface the line named, e.g. `show arp gi 0`.
 * @ingroup SHOW
 */

#ifndef SHOW_INTERFACE_FILTER_HPP
#define SHOW_INTERFACE_FILTER_HPP

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "interface/configs/InterfaceType.hpp"

namespace show
{
/// @brief The interface type and number a line ended with, as typed; empty when it named none.
using TypedInterface = std::optional<std::pair<std::string, std::string>>;

namespace detail
{
inline bool isNumber(const std::string& s)
{
    return !s.empty() && std::ranges::all_of(s, [](unsigned char c) { return std::isdigit(c) || c == '/' || c == '.'; });
}

// True when @p s abbreviates one of the interface types ("gi" for GigabitEthernet); a word like "ospf" does not.
inline bool isInterfaceType(const std::string& s)
{
    if (s.size() < 2) return false;
    const auto prefixOf = [&](const char* name) {
        const std::string n = name;
        return s.size() <= n.size() &&
               std::equal(s.begin(), s.end(), n.begin(), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
    };
    bool found = false;
#define X(name, str) found = found || prefixOf(str);
    INTERFACE_TYPE_FIRST(X)
    INTERFACE_TYPE_REST(X)
#undef X
    return found;
}

inline bool isKeyword(const std::string& s)
{
    std::string lower;
    for (unsigned char c : s) lower += static_cast<char>(std::tolower(c));
    return lower == "show" || lower == "ip" || lower == "arp" || lower == "interface" || lower == "interfaces" || lower == "brief";
}
}

/// @brief Reads `<type> <number>` off the end of the typed words, which is how every interface argument is spelled.
inline TypedInterface typedInterface(const std::vector<std::string>& words)
{
    if (words.size() < 2) return std::nullopt;
    const std::string& number = words.back();
    const std::string& type = words[words.size() - 2];
    if (!detail::isNumber(number) || !detail::isInterfaceType(type) || detail::isKeyword(type)) return std::nullopt;
    return std::pair{type, number};
}

/// @brief True when @p rowName ("GigabitEthernet 0") is the interface @p typed names; the type may be abbreviated ("gi").
inline bool namesInterface(const TypedInterface& typed, const std::string& rowName)
{
    if (!typed) return true;
    const size_t space = rowName.find(' ');
    if (space == std::string::npos) return false;
    const std::string type = rowName.substr(0, space);
    const std::string number = rowName.substr(space + 1);
    if (number != typed->second || typed->first.size() > type.size()) return false;
    return std::equal(typed->first.begin(), typed->first.end(), type.begin(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}
}

#endif // SHOW_INTERFACE_FILTER_HPP
