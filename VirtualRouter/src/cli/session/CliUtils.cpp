// CliUtils.cpp

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <utility>
#include <IPAddress.h>
#include <Mac.hpp>
#include <regex>
#include <Global.h>

#include "cli/session/CliSession.h"
#include "CliUtils.h"


namespace cli::utils
{
bool extractInterfaceId(std::string_view typeStr, std::string_view idStr, interface::InterfaceKey& key)
{
    interface::InterfaceType type = interface::getInterfaceType(typeStr);
    if (type == interface::InterfaceType::UNDEFINED) return false;
    float id;
    if (!utils::stofloat(id, idStr))
        return false;
    key = {type, id};
    return true;
}

bool extractSubnetMask(uint32_t mask, uint8_t& plen)
{
    if (mask == 0)
    {
        plen = 0;
        return true;
    }

    uint8_t leadingOnes = static_cast<uint8_t>(__builtin_clz(~mask));
    uint8_t onesCount = static_cast<uint8_t>(__builtin_popcount(mask));

    if (onesCount != leadingOnes)
        return false;

    plen = onesCount;
    return true;
}

bool extractMaskLength(std::string_view mask, uint8_t& plen)
{
    types::IPv4Address bits;
    if (!types::IPv4Address::tryParse(mask, bits)) return false;

    if (extractSubnetMask(bits.addr, plen)) return true;
    return extractSubnetMask(~bits.addr, plen);
}

bool extractIPAddress(std::string_view str, types::IPAddress& addr)
{
    return types::IPAddress::tryParse(str, addr);
}

bool extractIPv4Address(std::string_view str, types::IPv4Address& addr)
{
    return types::IPv4Address::tryParse(str, addr);
}

bool extractIPv6Address(std::string_view str, types::IPv6Address& addr)
{
    return types::IPv6Address::tryParse(str, addr);
}

bool extractIPPrefix(std::string_view addr, types::IPPrefix& prefix)
{
    return types::IPPrefix::tryParse(addr, prefix);
}

bool extractIPv4Prefix(std::string_view addr, types::IPv4Prefix& prefix)
{
    return types::IPv4Prefix::tryParse(addr, prefix);
}

bool extractIPv6Prefix(std::string_view addr, types::IPv6Prefix& prefix)
{
    return types::IPv6Prefix::tryParse(addr, prefix);
}

bool extractIPv4Prefix(std::string_view addr, std::string_view mask, types::IPPrefix& prefix)
{
    types::IPv4Address maskAddr;
    if (!types::IPv4Address::tryParse(mask, maskAddr)) return false;
    types::IPv4Address addrVal;
    if (!types::IPv4Address::tryParse(addr, addrVal)) return false;
    const uint32_t maskInt = maskAddr.addr;
    const uint32_t addrInt = addrVal.addr;
    prefix.setV4(addrInt);
    if (extractSubnetMask(maskInt, prefix.prefixLength)) return true;
    return extractSubnetMask(~maskInt, prefix.prefixLength);
}

bool extractIPv4Prefix(std::string_view addr, std::string_view mask, types::IPv4Prefix& prefix)
{
    types::IPv4Address maskAddr;
    if (!types::IPv4Address::tryParse(mask, maskAddr)) return false;
    types::IPv4Address addrVal;
    if (!types::IPv4Address::tryParse(addr, addrVal)) return false;
    const uint32_t maskInt = maskAddr.addr;
    const uint32_t addrInt = addrVal.addr;
    prefix.addr = addrInt;
    if (extractSubnetMask(maskInt, prefix.prefixLength)) return true;
    return extractSubnetMask(~maskInt, prefix.prefixLength);
}

bool extractMacAddress(std::string_view str, types::Mac& mac)
{
    return types::Mac::tryParse(str, mac);
}

bool matchNumericRange(std::string_view input, std::string_view pattern)
{
    if (pattern.size() < 5 || pattern.front() != '<' || pattern.back() != '>')
        return false;
    std::string_view range = pattern.substr(1, pattern.size() - 2);
    size_t dashPos = range.find('-');
    if (dashPos == std::string_view::npos) return false;
    uint64_t lo = 0, hi = 0;
    if (!stouint(hi, range.data() + dashPos + 1, range.data() + range.size()) ||
        !stouint(lo, range.data(), dashPos))
        return false;
    uint64_t val = 0 ;
    if (!stouint(val, input)) return false;
    return val >= lo && val <= hi;
}

bool isNumericRange(std::string_view p)
{
    static const std::regex pattern(R"(<-?\d+-\-?\d+>)");
    return std::regex_match(p.begin(), p.end(), pattern);
}

bool isHexString(std::string_view s)
{
    if (s.size() < 3 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
    std::string_view digits = s.substr(2);
    return std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isxdigit(c); });
}

bool isIPv4Address(std::string_view address)
{
    return types::IPv4Address::isValid(address);
}

bool isIPv6Address(std::string_view address)
{
    return types::IPv6Address::isValid(address);
}

bool isIPv4AddressWithMask(std::string_view addressWithMask)
{
    return types::IPv4Prefix::isValid(addressWithMask);
}

bool isIPv6AddressWithMask(std::string_view addressWithMask)
{
    return types::IPv6Prefix::isValid(addressWithMask);
}

bool isMACAddress(std::string_view macAddress)
{
    return types::Mac::isValid(macAddress);
}

bool isNumber(std::string_view s)
{
    return !s.empty() && std::all_of(s.begin(), s.end(), ::isdigit);
}

[[maybe_unused]] std::optional<std::pair<std::string_view, std::string_view>> splitMiddle(std::string_view s, char delim)
{
    auto pos = s.find(delim);
    if (pos == std::string_view::npos) return std::nullopt;
    return std::make_pair(s.substr(0, pos), s.substr(pos + 1));
}

std::string lowerStr(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c){ return static_cast<unsigned char>(std::tolower(c)); });
    return s;
}

bool lowerCmp(std::string_view s1, std::string_view s2)
{
    if (s1.size() != s2.size())
        return false;
    return std::equal(s1.begin(), s1.end(), s2.begin(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

bool partialLowerCmp(std::string_view partial, std::string_view s2)
{
    if (partial.size() > s2.size()) return false;
    return std::equal(partial.begin(), partial.end(), s2.begin(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

std::string trimLeft(const std::string& s)
{
    auto it = std::find_if(s.begin(), s.end(),
        [](unsigned char c){ return !std::isspace(c); });
    return std::string(it, s.end());
}

std::string getLastWord(const std::string& s)
{
    std::istringstream ss(s);
    std::string w, last;
    while (ss >> w) last = w;
    return last;
}
}
