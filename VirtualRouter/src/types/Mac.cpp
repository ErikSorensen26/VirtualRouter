// Mac.cpp

#include <cstdio>
#include <regex>
#include <string>

#include "Mac.hpp"

namespace types
{

Mac::Mac(std::string_view str)
    : mac(0)
{
    tryParse(str, *this);
}

std::string Mac::toString() const
{
    char buf[15];
    std::snprintf(buf, sizeof(buf), "%04x.%04x.%04x",
                 static_cast<unsigned>((mac >> 32) & 0xFFFFu),
                 static_cast<unsigned>((mac >> 16) & 0xFFFFu),
                 static_cast<unsigned>(mac & 0xFFFFu));
    return buf;
}

bool Mac::tryParse(std::string_view str, Mac& out)
{
    std::string hex;

    if (str.find('.') != std::string::npos)
    {
        if (str.length() != 14 || str[4] != '.' || str[9] != '.')
            return false;
        hex = std::string(str.substr(0, 4)) + std::string(str.substr(5, 4)) + std::string(str.substr(10, 4));
    }
    else
    {
        if (str.length() != 17)
            return false;
        for (size_t i = 0; i < str.length(); i += 3)
        {
            if (i + 1 >= str.length())
                return false;
            hex += str[i];
            hex += str[i + 1];
        }
    }

    if (hex.length() != 12) return false;

    uint64_t packed = 0;
    for (char c : hex)
    {
        uint8_t nibble;
        if (c >= '0' && c <= '9')      nibble = static_cast<uint8_t>(c - '0');
        else if (c >= 'a' && c <= 'f') nibble = static_cast<uint8_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') nibble = static_cast<uint8_t>(c - 'A' + 10);
        else return false;

        packed = (packed << 4) | nibble;
    }

    out.mac = packed;
    return true;
}

bool Mac::isValid(std::string_view s)
{
    static std::regex macRegex(R"(^([0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}|[0-9A-Fa-f]{4}\.[0-9A-Fa-f]{4}\.[0-9A-Fa-f]{4})$)");
    return std::regex_match(s.begin(), s.end(), macRegex);
}

} // namespace types
