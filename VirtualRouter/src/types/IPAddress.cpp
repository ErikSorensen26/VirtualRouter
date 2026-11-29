// IPAddress.cpp

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <regex>

#include <ByteUtils.hpp>
#include "IPAddress.h"

namespace types
{

namespace
{
inline bool isDec(char c)
{
    return (unsigned)(c - '0') <= 9;
}

inline bool isHex(char c)
{
    return ((unsigned)(c - '0') <= 9) ||
           ((unsigned)(c - 'a') <= 5) ||
           ((unsigned)(c - 'A') <= 5);
}

inline uint8_t hexVal(char c)
{
    return (c <= '9') ? static_cast<uint8_t>(c - '0') :
           (c <= 'F') ? static_cast<uint8_t>(c - 'A' + 10) :
                        static_cast<uint8_t>(c - 'a' + 10);
}

/// @brief Writes @p v in decimal at @p out (no terminator) and returns the end; @p v is at most 255 for every caller.
inline char* writeDecimal(char* out, unsigned v)
{
    if (v >= 100) *out++ = static_cast<char>('0' + v / 100);
    if (v >= 10) *out++ = static_cast<char>('0' + v / 10 % 10);
    *out++ = static_cast<char>('0' + v % 10);
    return out;
}

/// @brief Writes dotted-quad text for @p a at @p out (at most 15 characters, no terminator) and returns the end.
inline char* writeIPv4(char* out, uint32_t a)
{
    out = writeDecimal(out, (a >> 24) & 0xFF);
    *out++ = '.';
    out = writeDecimal(out, (a >> 16) & 0xFF);
    *out++ = '.';
    out = writeDecimal(out, (a >> 8) & 0xFF);
    *out++ = '.';
    return writeDecimal(out, a & 0xFF);
}

/// @brief Writes the compressed IPv6 text of @p addr at @p out (at most 39 characters, no terminator) and returns the end.
char* writeIPv6(char* out, __uint128_t addr)
{
    static constexpr char DIGITS[] = "0123456789abcdef";

    uint16_t groups[8];
    for (int i = 0; i < 8; ++i)
        groups[i] = static_cast<uint16_t>((addr >> ((7 - i) * 16)) & 0xFFFF);

    int bestStart = -1, bestLen = 0;
    int runStart = -1, runLen = 0;
    for (int i = 0; i < 8; ++i)
    {
        if (groups[i] == 0)
        {
            if (runStart < 0) runStart = i;
            ++runLen;
            if (runLen > bestLen) { bestLen = runLen; bestStart = runStart; }
        }
        else
        {
            runStart = -1;
            runLen = 0;
        }
    }
    if (bestLen < 2) bestStart = -1; // A lone zero group is spelled out, not compressed.

    char* const begin = out;
    for (int i = 0; i < 8; )
    {
        if (i == bestStart)
        {
            *out++ = ':';
            *out++ = ':';
            i += bestLen;
            continue;
        }
        if (out != begin && out[-1] != ':') *out++ = ':';
        const unsigned g = groups[i];
        if (g >= 0x1000) *out++ = DIGITS[g >> 12];
        if (g >= 0x100) *out++ = DIGITS[(g >> 8) & 0xF];
        if (g >= 0x10) *out++ = DIGITS[(g >> 4) & 0xF];
        *out++ = DIGITS[g & 0xF];
        ++i;
    }
    return out;
}

/// @brief Writes "/<length>" at @p out and returns the end.
inline char* writeLength(char* out, uint8_t length)
{
    *out++ = '/';
    return writeDecimal(out, length);
}

bool ipv4(std::string_view s, uint32_t& addr)
{
    const char* p = s.data();
    const char* end = p + s.size();

    uint32_t result = 0;
    uint32_t octet = 0;
    int dots = 0;
    int digits = 0;

    for (; p != end; ++p)
    {
        char c = *p;
        if (isDec(c))
        {
            octet = octet * 10 + static_cast<uint32_t>(c - '0');
            if (octet > 255) return false;
            digits++;
        }
        else if (c == '.')
        {
            if (digits == 0 || ++dots > 3) return false;
            result = (result << 8) | octet;
            octet = 0;
            digits = 0;
        }
        else return false;
    }

    if (dots != 3 || digits == 0) return false;
    result = (result << 8) | octet;
    addr = result;
    return true;
}

bool ipv6(std::string_view s, __uint128_t& addr)
{
    const char* p = s.data();
    const char* end = p + s.size();

    uint16_t parts[8] = {};
    int idx = 0;
    int compress = -1;

    uint16_t value = 0;
    int hexDigits = 0;

    for (; p != end; ++p)
    {
        char c = *p;

        if (isHex(c))
        {
            value = static_cast<uint16_t>(value << 4) | hexVal(c);
            if (++hexDigits > 4) return false;
        }
        else if (c == ':')
        {
            if (p + 1 < end && *(p + 1) == ':')
            {
                if (compress != -1) return false;
                if (hexDigits > 0)
                {
                    if (idx >= 8) return false;
                    parts[idx++] = value;
                    value = 0;
                    hexDigits = 0;
                }
                compress = idx;
                ++p;
            }
            else
            {
                if (hexDigits == 0) return false;
                if (idx >= 8) return false;
                parts[idx++] = value;
                value = 0;
                hexDigits = 0;
            }
        }
        else
        {
            return false;
        }
    }

    if (hexDigits > 0)
    {
        if (idx >= 8) return false;
        parts[idx++] = value;
    }

    if (compress != -1)
    {
        int missing = 8 - idx;
        for (int i = idx - 1; i >= compress; --i)
            parts[i + missing] = parts[i];
        for (int i = 0; i < missing; ++i)
            parts[compress + i] = 0;
    }
    else if (idx != 8)
    {
        return false;
    }

    addr = 0;
    for (int i = 0; i < 8; ++i)
        addr = (addr << 16) | parts[i];

    return true;
}

bool ipv4Prefix(std::string_view s, uint32_t& addr, uint8_t& len)
{
    auto slash = s.find('/');
    if (slash == std::string::npos) return false;

    std::string_view ip = s.substr(0, slash);
    std::string_view plenStr = s.substr(slash + 1);

    if (!ipv4(ip, addr)) return false;

    if (plenStr.empty()) return false;
    uint32_t plen = 0;
    for (char c : plenStr)
    {
        if (c < '0' || c > '9') return false;
        plen = plen * 10 + static_cast<uint8_t>(c - '0');
        if (plen > 32) return false;
    }
    len = static_cast<uint8_t>(plen);
    return true;
}

bool ipv6Prefix(std::string_view s, __uint128_t& addr, uint8_t& len)
{
    auto slash = s.find('/');
    if (slash == std::string::npos) return false;

    std::string_view ip = s.substr(0, slash);
    std::string_view plenStr = s.substr(slash + 1);

    if (!ipv6(ip, addr)) return false;

    if (plenStr.empty()) return false;
    uint32_t plen = 0;
    for (char c : plenStr)
    {
        if (c < '0' || c > '9') return false;
        plen = plen * 10 + static_cast<uint8_t>(c - '0');
        if (plen > 128) return false;
    }
    len = static_cast<uint8_t>(plen);
    return true;
}

}

IPAddress::IPAddress(const IPAddress& other, uint8_t plen)
    : IPAddress(other.raw, plen)
{}

IPAddress::IPAddress(const IPPrefix& other, uint8_t plen)
    : IPAddress(other.addr, plen)
{}

IPAddress::IPAddress(uint32_t addr)
    : raw((static_cast<__uint128_t>(addr)) | (__uint128_t{0xFFFF} << 32))
{}

IPAddress::IPAddress(uint32_t addr, uint8_t plen)
    : IPAddress(addr)
{
    addPrefixLen(plen);
}

IPAddress::IPAddress(__uint128_t addr)
    : raw(addr)
{}

IPAddress::IPAddress(__uint128_t addr, uint8_t plen)
    : raw(addr)
{
    addPrefixLen(plen);
}

IPAddress::IPAddress(const uint8_t* bytes, AddressFamily af)
{
    if (af == AddressFamily::IPv4)
    {
        uint32_t ipv4 = utils::read<uint32_t>(bytes);
        raw = (static_cast<__uint128_t>(ipv4)) | (__uint128_t{0xFFFF} << 32);
    }
    else if (af == AddressFamily::IPv6)
    {
        raw = utils::read<__uint128_t>(bytes);
    }
    else
    {
        throw std::runtime_error("Invalid Address Family");
    }
}

IPAddress::IPAddress(const uint8_t* bytes, AddressFamily af, uint8_t plen)
    : IPAddress(bytes, af)
{
    addPrefixLen(plen);
}

bool IPAddress::contains(IPAddress ip, uint8_t prefixLength) const
{
    if (ip.isIPv4())
    {
        if (!isIPv4()) return false;
        uint32_t mask = v4Mask(prefixLength);
        return (static_cast<uint32_t>(v4raw()) & mask) == (ip.v4() & mask);
    }
    else
    {
        if (isIPv4()) return false;
        __uint128_t mask = v6Mask(prefixLength);
        return (static_cast<__uint128_t>(v6raw()) & mask) == (ip.v6() & mask);
    }
}

void IPAddress::addPrefixLen(uint8_t newPrefixLen)
{
    if (isIPv4())
    {
        uint32_t v4 = static_cast<uint32_t>(v4raw());
        v4 = newPrefixLen == 0 ? 0u : v4 & (0xFFFFFFFFu << (32 - newPrefixLen));
        raw = static_cast<__uint128_t>(v4) | (__uint128_t{0xFFFF} << 32);
    }
    else
    {
        raw = newPrefixLen == 0
            ? (__uint128_t)0
            : raw & ((__uint128_t)(-1) << (128 - newPrefixLen));
    }
}

bool IPAddress::isMulticast() const
{
    if (isIPv4())
    {
        return (v4raw()[0] & 0xE0) == 0xE0;
    }
    else if (isIPv6())
    {
        return v6raw()[0] == 0xFF;
    }
    return false;
}

bool IPAddress::isLocalLink() const
{
    return isIPv6() && v6raw()[0] == 0xFE && (v6raw()[1] & 0xC0) == 0x80;
}

bool IPAddress::isGlobalUnicast() const
{
    return isIPv6() && v6raw()[0] == 0xFD;
}

bool IPAddress::isLocalUnicast() const
{
    return isIPv6() && (v6raw()[0] &0xE0) == 0x20;
}

uint8_t IPAddress::getDefaultMask() const
{
    if (!isIPv4()) return 0;
    if (v4raw()[0] <= 127) // Class A
        return IP_CLASS_A_PREFIX;
    else if (v4raw()[0] <= 191) // Class B
        return IP_CLASS_B_PREFIX;
    else if (v4raw()[0] <= 223) // Class C
        return IP_CLASS_C_PREFIX;
    else
        return 0;
}

NetworkSpan<uint32_t>& IPAddress::v4raw()
{
    if constexpr (utils::isLittleEndian)
        return *reinterpret_cast<NetworkSpan<uint32_t>*>(&raw);
    else
        return *reinterpret_cast<NetworkSpan<uint32_t>*>(reinterpret_cast<uint32_t*>(&raw) + 3);
}

const NetworkSpan<uint32_t>& IPAddress::v4raw() const
{
    if constexpr (utils::isLittleEndian)
        return *reinterpret_cast<const NetworkSpan<uint32_t>*>(&raw);
    else
        return *reinterpret_cast<const NetworkSpan<uint32_t>*>(reinterpret_cast<const uint32_t*>(&raw) + 3);
}

NetworkSpan<__uint128_t>& IPAddress::v6raw()
{
    return *reinterpret_cast<NetworkSpan<__uint128_t>*>(&raw);
}

const NetworkSpan<__uint128_t>& IPAddress::v6raw() const
{
    return *reinterpret_cast<const NetworkSpan<__uint128_t>*>(&raw);
}

bool IPAddress::operator==(const IPAddress& o) const
{
    return raw == o.raw;
}

bool IPAddress::operator!=(const IPAddress& o) const
{
    return raw != o.raw;
}

bool IPAddress::operator<(const IPAddress& o) const
{
    return raw < o.raw;
}

bool IPAddress::operator>(const IPAddress& o) const
{
    return raw > o.raw;
}

bool IPAddress::operator<=(const IPAddress& o) const
{
    return raw <= o.raw;
}

bool IPAddress::operator>=(const IPAddress& o) const
{
    return raw >= o.raw;
}

bool IPAddress::operator==(const IPv4Address& o) const
{
    return v4() == o.addr;
}

bool IPAddress::operator!=(const IPv4Address& o) const
{
    return v4() != o.addr;
}

bool IPAddress::operator<(const IPv4Address& o) const
{
    return v4() < o.addr;
}

bool IPAddress::operator>(const IPv4Address& o) const
{
    return v4() > o.addr;
}

bool IPAddress::operator<=(const IPv4Address& o) const
{
    return v4() <= o.addr;
}

bool IPAddress::operator>=(const IPv4Address& o) const
{
    return v4() >= o.addr;
}

bool IPAddress::operator==(const IPv6Address& o) const
{
    return raw == o.addr;
}

bool IPAddress::operator!=(const IPv6Address& o) const
{
    return raw != o.addr;
}

bool IPAddress::operator<(const IPv6Address& o) const
{
    return raw < o.addr;
}

bool IPAddress::operator>(const IPv6Address& o) const
{
    return raw > o.addr;
}

bool IPAddress::operator<=(const IPv6Address& o) const
{
    return raw <= o.addr;
}

bool IPAddress::operator>=(const IPv6Address& o) const
{
    return raw >= o.addr;
}

IPv4Address::IPv4Address(uint32_t a)
    : addr(a)
{}

IPv4Address::IPv4Address(uint32_t a, uint8_t plen)
    : addr(a)
{
    addPrefixLen(plen);
}

IPv4Address::IPv4Address(const uint8_t* bytes)
    : addr(utils::read<uint32_t>(bytes))
{}

IPv4Address::IPv4Address(const uint8_t* bytes, uint8_t plen)
    : addr(utils::read<uint32_t>(bytes))
{
    addPrefixLen(plen);
}

NetworkSpan<uint32_t>& IPv4Address::raw()
{
    return *reinterpret_cast<NetworkSpan<uint32_t>*>(&addr);
}

const NetworkSpan<uint32_t>& IPv4Address::raw() const
{
    return *reinterpret_cast<const NetworkSpan<uint32_t>*>(&addr);
}

bool IPv4Address::contains(IPv4Address ip, uint8_t prefixLen) const
{
    if (prefixLen == 0) return true;
    uint32_t mask = prefixLen == 32 ? 0xFFFFFFFFu : 0xFFFFFFFFu << (32 - prefixLen);
    return (addr & mask) == (ip.addr & mask);
}

void IPv4Address::addPrefixLen(uint8_t newPrefixLen)
{
    addr = newPrefixLen == 0 ? 0u : addr & (0xFFFFFFFFu << (32 - newPrefixLen));
}

bool IPv4Address::isMulticast() const
{
    return (raw()[0] & 0xE0) == 0xE0;
}

uint8_t IPv4Address::getDefaultMask() const
{
    if (raw()[0] <= 127) // Class A
        return IP_CLASS_A_PREFIX;
    else if (raw()[0] <= 191) // Class B
        return IP_CLASS_B_PREFIX;
    else if (raw()[0] <= 223) // Class C
        return IP_CLASS_C_PREFIX;
    else
        return 0;
}

IPv6Address::IPv6Address(__uint128_t a)
    : addr(a)
{}

IPv6Address::IPv6Address(__uint128_t a, uint8_t plen)
    : addr(a)
{
    addPrefixLen(plen);
}

IPv6Address::IPv6Address(const uint8_t* bytes)
    : addr(utils::read<__uint128_t>(bytes))
{}

IPv6Address::IPv6Address(const uint8_t* bytes, uint8_t plen)
    : addr(utils::read<__uint128_t>(bytes))
{
    addPrefixLen(plen);
}

NetworkSpan<__uint128_t>& IPv6Address::raw()
{
    return *reinterpret_cast<NetworkSpan<__uint128_t>*>(&addr);
}

const NetworkSpan<__uint128_t>& IPv6Address::raw() const
{
    return *reinterpret_cast<const NetworkSpan<__uint128_t>*>(&addr);
}

bool IPv6Address::contains(IPv6Address ip, uint8_t prefixLen)
{
    if (prefixLen == 0) return true;
    __uint128_t mask = prefixLen == 128 ? (__uint128_t)-1 : (__uint128_t(-1) << (128 - prefixLen));
    return (addr & mask) == (ip.addr & mask);
}

void IPv6Address::addPrefixLen(uint8_t newPrefixLen)
{
    addr = newPrefixLen == 0 ? (__uint128_t)0
        : addr & ((__uint128_t)(-1) << (128 - newPrefixLen));
}

bool IPv6Address::isMulticast() const
{
    return raw()[0] == 0xFF;
}

bool IPv6Address::isLocalLink() const
{
    return raw()[0] == 0xFE && (raw()[1] & 0xC0) == 0x80;
}

bool IPv6Address::isGlobalUnicast() const
{
    return raw()[0] == 0xFD;
}

bool IPv6Address::isLocalUnicast() const
{
    return (raw()[0] &0xE0) == 0x20;
}

IPPrefix::IPPrefix(AddressFamily family)
    : addr(family == AddressFamily::IPv4 ? (__uint128_t{0xFFFF} << 32) : 0)
{}

IPPrefix::IPPrefix(const IPv4Prefix& prefix)
    : addr(static_cast<__uint128_t>(prefix.addr) | (__uint128_t{0xFFFF} << 32)), prefixLength(prefix.prefixLength)
{}

IPPrefix::IPPrefix(const IPv6Prefix& prefix)
    : addr(prefix.addr), prefixLength(prefix.prefixLength)
{}

IPPrefix::IPPrefix(const IPAddress& ip, uint8_t prefix, bool maintainAddress)
    : addr(ip.raw)
{
    if (!maintainAddress)
        addPrefixLen(prefix);
    else
        prefixLength = prefix;
}

IPPrefix::IPPrefix(uint32_t ip, uint8_t prefix, bool maintainAddress)
    : addr((static_cast<__uint128_t>(ip)) | (__uint128_t{0xFFFF} << 32))
{
    if (!maintainAddress)
        addPrefixLen(prefix);
    else
        prefixLength = prefix;
}

IPPrefix::IPPrefix(__uint128_t ip, uint8_t prefix, bool maintainAddress)
    : addr(ip)
{
    if (!maintainAddress)
        addPrefixLen(prefix);
    else
        prefixLength = prefix;
}

IPPrefix::IPPrefix(const uint8_t* ip, uint8_t prefix, AddressFamily family, bool maintainAddress)
{
    if (maintainAddress)
    {
        if (family == AddressFamily::IPv4)
        {
            addr = static_cast<__uint128_t>(utils::read<uint32_t>(ip)) | (__uint128_t{0xFFFF} << 32);
            prefixLength = prefix;
        }
        else
        {
            addr = utils::read<__uint128_t>(ip);
            prefixLength = prefix;
        }
    }
    else
    {
        if (family == AddressFamily::IPv4)
        {
            addr = utils::read<uint32_t>(ip, (prefix + 7) / 8) | (__uint128_t{0xFFFF} << 32);
            addPrefixLen(prefix);
        }
        else
        {
            addr = utils::read<__uint128_t>(ip, (prefix + 7) / 8);
            addPrefixLen(prefix);
        }
    }
}

NetworkSpan<uint32_t>& IPPrefix::v4raw()
{
    if constexpr (utils::isLittleEndian)
        return *reinterpret_cast<NetworkSpan<uint32_t>*>(&addr);
    else
        return *reinterpret_cast<NetworkSpan<uint32_t>*>(reinterpret_cast<uint32_t*>(&addr) + 3);
}

const NetworkSpan<uint32_t>& IPPrefix::v4raw() const
{
    if constexpr (utils::isLittleEndian)
        return *reinterpret_cast<const NetworkSpan<uint32_t>*>(&addr);
    else
        return *reinterpret_cast<const NetworkSpan<uint32_t>*>(reinterpret_cast<const uint32_t*>(&addr) + 3);
}

NetworkSpan<__uint128_t>& IPPrefix::v6raw()
{
    return *reinterpret_cast<NetworkSpan<__uint128_t>*>(&addr);
}

const NetworkSpan<__uint128_t>& IPPrefix::v6raw() const
{
    return *reinterpret_cast<const NetworkSpan<__uint128_t>*>(&addr);
}

uint32_t IPPrefix::getMask() const
{
    if (prefixLength == 0) return 0u;
    if (prefixLength >= 32) return 0xFFFFFFFFu;
    return 0xFFFFFFFFu << (32 - prefixLength);
}

uint8_t IPPrefix::getDefaultMask() const
{
    if (!isIPv4()) return 0;
    if (v4raw()[0] <= 127) // Class A
        return IP_CLASS_A_PREFIX;
    else if (v4raw()[0] <= 191) // Class B
        return IP_CLASS_B_PREFIX;
    else if (v4raw()[0] <= 223) // Class C
        return IP_CLASS_C_PREFIX;
    else
        return 0;
}

bool IPPrefix::applyClassful()
{
    if (!isIPv4()) return false;
    if (v4raw()[0] <= 127) // Class A
        addPrefixLen(IP_CLASS_A_PREFIX);
    else if (v4raw()[0] <= 191) // Class B
        addPrefixLen(IP_CLASS_B_PREFIX);
    else if (v4raw()[0] <= 223) // Class C
        addPrefixLen(IP_CLASS_C_PREFIX) ;
    else
        return false;
    return true;
}

bool IPPrefix::contains(const IPPrefix& other) const
{
    if (isIPv4() != other.isIPv4())
        return false;

    if (isIPv4())
    {
        uint32_t mask = v4Mask(prefixLength);
        return (static_cast<uint32_t>(other.v4raw()) & mask) == (static_cast<uint32_t>(v4raw()) & mask);
    }
    else
    {
        __uint128_t mask = v6Mask(prefixLength);
        return (static_cast<__uint128_t>(other.v6raw()) & mask) == (static_cast<__uint128_t>(v6raw()) & mask);
    }
}

bool IPPrefix::contains(const IPAddress& ip) const
{
    if (ip.isIPv4())
    {
        if (!isIPv4()) return false;
        uint32_t mask = v4Mask(prefixLength);
        return (static_cast<uint32_t>(v4raw()) & mask) == (ip.v4() & mask);
    }
    else
    {
        if (isIPv4()) return false;
        __uint128_t mask = v6Mask(prefixLength);
        return (static_cast<__uint128_t>(v6raw()) & mask) == (ip.v6() & mask);
    }
}

void IPPrefix::addPrefixLen(uint8_t newPrefixLen)
{
    prefixLength = newPrefixLen;
    if (isIPv4())
    {
        uint32_t v4 = v4raw();
        v4 = newPrefixLen == 0 ? 0u : v4 & (0xFFFFFFFFu << (32 - newPrefixLen));
        addr = static_cast<__uint128_t>(v4) | (__uint128_t{0xFFFF} << 32);
    }
    else
    {
        addr = newPrefixLen == 0
            ? (__uint128_t)0
            : addr & ((__uint128_t)(-1) << (128 - newPrefixLen));
    }
}

bool IPPrefix::isMulticast() const
{
    if (isIPv4())
    {
        return (v4raw()[0] & 0xE0) == 0xE0;
    }
    else if (isIPv6())
    {
        return v6raw()[0] == 0xFF;
    }
    return false;
}

bool IPPrefix::isLocalLink() const
{
    return isIPv6() && v6raw()[0] == 0xFE && (v6raw()[1] & 0xC0) == 0x80;
}

bool IPPrefix::isGlobalUnicast() const
{
    return isIPv6() && v6raw()[0] == 0xFD;
}

bool IPPrefix::isLocalUnicast() const
{
    return isIPv6() && (v6raw()[0] &0xE0) == 0x20;
}

bool IPPrefix::operator==(const IPPrefix& o) const
{
    return addr == o.addr && prefixLength == o.prefixLength;
}

bool IPPrefix::operator!=(const IPPrefix& o) const
{
    return addr != o.addr || prefixLength != o.prefixLength;
}

bool IPPrefix::operator<(const IPPrefix& o) const
{
    if (addr != o.addr) return addr < o.addr;
    return prefixLength < o.prefixLength;
}

bool IPPrefix::operator>(const IPPrefix& o) const
{
    if (addr != o.addr) return addr > o.addr;
    return prefixLength > o.prefixLength;
}

bool IPPrefix::operator<=(const IPPrefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPPrefix::operator>=(const IPPrefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

bool IPPrefix::operator==(const IPv4Prefix& o) const
{
    return v4() == o.addr && prefixLength == o.prefixLength;
}

bool IPPrefix::operator!=(const IPv4Prefix& o) const
{
    return v4() != o.addr || prefixLength != o.prefixLength;
}

bool IPPrefix::operator< (const IPv4Prefix& o) const
{
    if (v4() != o.addr) return v4() < o.addr;
    return prefixLength < o.prefixLength;
}

bool IPPrefix::operator> (const IPv4Prefix& o) const
{
    if (v4() != o.addr) return v4() > o.addr;
    return prefixLength > o.prefixLength;
}

bool IPPrefix::operator<=(const IPv4Prefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPPrefix::operator>=(const IPv4Prefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

bool IPPrefix::operator==(const IPv6Prefix& o) const
{
    return addr == o.addr && prefixLength == o.prefixLength;
}

bool IPPrefix::operator!=(const IPv6Prefix& o) const
{
    return addr != o.addr || prefixLength != o.prefixLength;
}

bool IPPrefix::operator< (const IPv6Prefix& o) const
{
    if (addr == o.addr) return addr < o.addr;
    return prefixLength < o.addr;
}

bool IPPrefix::operator> (const IPv6Prefix& o) const
{
    if (addr == o.addr) return addr > o.addr;
    return prefixLength > o.prefixLength;
}

bool IPPrefix::operator<=(const IPv6Prefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPPrefix::operator>=(const IPv6Prefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

IPv4Prefix::IPv4Prefix(const IPAddress& ip, uint8_t prefix, bool maintainAddress)
    : addr(ip.v4())
{
    if (!maintainAddress)
        addPrefixLen(prefix);
    else
        prefixLength = prefix;
}

IPv4Prefix::IPv4Prefix(const IPPrefix& prefix)
    : addr(prefix.v4()), prefixLength(prefix.prefixLength)
{}

IPv4Prefix::IPv4Prefix(uint32_t ip, uint8_t prefix, bool maintainAddress)
    : addr(ip)
{
    if (!maintainAddress)
        addPrefixLen(prefix);
    else
        prefixLength = prefix;
}

IPv4Prefix::IPv4Prefix(const uint8_t* bytes, uint8_t prefix, bool maintainAddress)
{
    if (maintainAddress)
    {
        addr = utils::read<uint32_t>(bytes);
        prefixLength = prefix;
    }
    else
    {
        addr = utils::read<uint32_t>(bytes, (prefix + 7) / 8);
        addPrefixLen(prefix);
    }
}

NetworkSpan<uint32_t>& IPv4Prefix::raw()
{
    return *reinterpret_cast<NetworkSpan<uint32_t>*>(&addr);
}

const NetworkSpan<uint32_t>& IPv4Prefix::raw() const
{
    return *reinterpret_cast<const NetworkSpan<uint32_t>*>(&addr);
}

uint32_t IPv4Prefix::getMask() const
{
    if (prefixLength == 0) return 0u;
    if (prefixLength >= 32) return 0xFFFFFFFFu;
    return 0xFFFFFFFFu << (32 - prefixLength);
}

uint8_t IPv4Prefix::getDefaultMask() const
{
    if (raw()[0] <= 127) // Class A
        return IP_CLASS_A_PREFIX;
    else if (raw()[0] <= 191) // Class B
        return IP_CLASS_B_PREFIX;
    else if (raw()[0] <= 223) // Class C
        return IP_CLASS_C_PREFIX;
    else
        return 0;
}

bool IPv4Prefix::applyClassful()
{
    if (raw()[0] <= 127) // Class A
        addPrefixLen(IP_CLASS_A_PREFIX);
    else if (raw()[0] <= 191) // Class B
        addPrefixLen(IP_CLASS_B_PREFIX);
    else if (raw()[0] <= 223) // Class C
        addPrefixLen(IP_CLASS_C_PREFIX) ;
    else
        return false;
    return true;
}

bool IPv4Prefix::contains(IPv4Prefix other) const
{
    uint32_t mask = v4Mask(prefixLength);
    return (other.addr & mask) == (addr & mask);
}

bool IPv4Prefix::contains(IPv4Address ip) const
{
    uint32_t mask = v4Mask(prefixLength);
    return (addr & mask) == (ip.addr & mask);
}

void IPv4Prefix::addPrefixLen(uint8_t newPrefixLen)
{
    prefixLength = newPrefixLen;
    addr = newPrefixLen == 0 ? 0u : addr & (0xFFFFFFFFu << (32 - newPrefixLen));
}

bool IPv4Prefix::isMulticast() const
{
    return (raw()[0] & 0xE0) == 0xE0;
}

bool IPv4Prefix::operator==(const IPv4Prefix& o) const
{
    return addr == o.addr && prefixLength == o.prefixLength;
}

bool IPv4Prefix::operator!=(const IPv4Prefix& o) const
{
    return addr != o.addr || prefixLength != o.prefixLength;
}

bool IPv4Prefix::operator<(const IPv4Prefix& o) const
{
    if (addr != o.addr) return addr < o.addr;
    return prefixLength < o.prefixLength;
}

bool IPv4Prefix::operator>(const IPv4Prefix& o) const
{
    if (addr != o.addr) return addr > o.addr;
    return prefixLength > o.prefixLength;
}

bool IPv4Prefix::operator<=(const IPv4Prefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPv4Prefix::operator>=(const IPv4Prefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

bool IPv4Prefix::operator==(const IPPrefix& o) const
{
    return addr == o.v4() && prefixLength == o.prefixLength;
}

bool IPv4Prefix::operator!=(const IPPrefix& o) const
{
    return addr != o.v4() || prefixLength != o.prefixLength;
}

bool IPv4Prefix::operator<(const IPPrefix& o) const
{
    if (addr != o.v4()) return addr < o.v4();
    return prefixLength < o.prefixLength;
}

bool IPv4Prefix::operator>(const IPPrefix& o) const
{
    if (addr != o.v4()) return addr > o.v4();
    return prefixLength > o.prefixLength;
}

bool IPv4Prefix::operator<=(const IPPrefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPv4Prefix::operator>=(const IPPrefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

IPv6Prefix::IPv6Prefix(const IPPrefix& prefix)
    : addr(prefix.v6()), prefixLength(prefix.prefixLength)
{}

IPv6Prefix::IPv6Prefix(const IPAddress& ip, uint8_t prefix, bool maintainAddress)
    : addr(ip.raw)
{
    if (!maintainAddress)
        addPrefixLen(prefix);
    else
        prefixLength = prefix;
}

IPv6Prefix::IPv6Prefix(__uint128_t ip, uint8_t prefix, bool maintainAddress)
    : addr(ip)
{
    if (maintainAddress)
        prefixLength = prefix;
    else
        addPrefixLen(prefix);
}

IPv6Prefix::IPv6Prefix(const uint8_t* bytes, uint8_t prefix, bool maintainAddress)
{
    if (maintainAddress)
    {
        addr = utils::read<__uint128_t>(bytes);
        prefixLength = prefix;
    }
    else
    {
        addr = utils::read<__uint128_t>(bytes, (prefix + 7) / 8);
        addPrefixLen(prefix);
    }
}

NetworkSpan<__uint128_t>& IPv6Prefix::raw()
{
    return *reinterpret_cast<NetworkSpan<__uint128_t>*>(&addr);
}

const NetworkSpan<__uint128_t>& IPv6Prefix::raw() const
{
    return *reinterpret_cast<const NetworkSpan<__uint128_t>*>(&addr);
}

bool IPv6Prefix::contains(const IPv6Prefix& other) const
{
    if (prefixLength == 0) return true;
    __uint128_t mask = prefixLength == 128 ? (__uint128_t)-1 : (__uint128_t(-1) << (128 - prefixLength));
    return (addr & mask) == (other.addr & mask);
}

bool IPv6Prefix::contains(const IPv6Address& ip) const
{
    if (prefixLength == 0) return true;
    __uint128_t mask = prefixLength == 128 ? (__uint128_t)-1 : (__uint128_t(-1) << (128 - prefixLength));
    return (addr & mask) == (ip.addr & mask);
}

void IPv6Prefix::addPrefixLen(uint8_t newPrefixLen)
{
    addr = newPrefixLen == 0
        ? (__uint128_t)0 : addr & ((__uint128_t)(-1) << (128 - newPrefixLen));
}

bool IPv6Prefix::isMulticast() const
{
    return raw()[0] == 0xFF;
}

bool IPv6Prefix::isLocalLink() const
{
    return raw()[0] == 0xFE && (raw()[1] & 0xC0) == 0x80;
}

bool IPv6Prefix::isGlobalUnicast() const
{
    return raw()[0] == 0xFD;
}

bool IPv6Prefix::isLocalUnicast() const
{
    return (raw()[0] &0xE0) == 0x20;
}

bool IPv6Prefix::operator==(const IPv6Prefix& o) const
{
    return addr == o.addr && prefixLength == o.prefixLength;
}

bool IPv6Prefix::operator!=(const IPv6Prefix& o) const
{
    return addr != o.addr || prefixLength != o.prefixLength;
}

bool IPv6Prefix::operator<(const IPv6Prefix& o) const
{
    if (addr != o.addr) return addr < o.addr;
    return prefixLength < o.prefixLength;
}

bool IPv6Prefix::operator>(const IPv6Prefix& o) const
{
    if (addr != o.addr) return addr > o.addr;
    return prefixLength > o.prefixLength;
}

bool IPv6Prefix::operator<=(const IPv6Prefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPv6Prefix::operator>=(const IPv6Prefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

bool IPv6Prefix::operator==(const IPPrefix& o) const
{
    return addr == o.addr && prefixLength == o.prefixLength;
}

bool IPv6Prefix::operator!=(const IPPrefix& o) const
{
    return addr != o.addr || prefixLength != o.prefixLength;
}

bool IPv6Prefix::operator<(const IPPrefix& o) const
{
    if (addr != o.addr) return addr < o.addr;
    return prefixLength < o.prefixLength;
}

bool IPv6Prefix::operator>(const IPPrefix& o) const
{
    if (addr != o.addr) return addr > o.addr;
    return prefixLength > o.prefixLength;
}

bool IPv6Prefix::operator<=(const IPPrefix& o) const
{
    if (*this == o) return true;
    return *this < o;
}

bool IPv6Prefix::operator>=(const IPPrefix& o) const
{
    if (*this == o) return true;
    return *this > o;
}

std::string IPv4Address::toString() const
{
    char text[16];
    return std::string(text, writeIPv4(text, addr));
}

std::string IPv6Address::toString() const
{
    char text[40];
    return std::string(text, writeIPv6(text, addr));
}

std::string IPAddress::toString() const
{
    char text[40];
    return std::string(text, isIPv4() ? writeIPv4(text, v4()) : writeIPv6(text, v6()));
}

std::string IPv4Prefix::toString() const
{
    char text[20];
    return std::string(text, writeLength(writeIPv4(text, addr), prefixLength));
}

std::string IPv6Prefix::toString() const
{
    char text[44];
    return std::string(text, writeLength(writeIPv6(text, addr), prefixLength));
}

std::string IPPrefix::toString() const
{
    char text[44];
    return std::string(text, writeLength(isIPv4() ? writeIPv4(text, v4()) : writeIPv6(text, v6()), prefixLength));
}


IPAddress::IPAddress(std::string_view str)
{
    tryParse(str, *this);
}

IPv4Address::IPv4Address(std::string_view str)
{
    tryParse(str, *this);
}

IPv6Address::IPv6Address(std::string_view str)
{
    tryParse(str, *this);
}

IPPrefix::IPPrefix(std::string_view str)
{
    tryParse(str, *this);
}

IPv4Prefix::IPv4Prefix(std::string_view str)
{
    tryParse(str, *this);
}

IPv6Prefix::IPv6Prefix(std::string_view str)
{
    tryParse(str, *this);
}


bool IPv4Address::tryParse(std::string_view str, IPv4Address& out)
{
    return ipv4(str, out.addr);
}

bool IPv6Address::tryParse(std::string_view str, IPv6Address& out)
{
    return ipv6(str, out.addr);
}

bool IPAddress::tryParse(std::string_view str, IPAddress& out)
{
    uint32_t v4 = 0;
    if (ipv4(str, v4))
    {
        out.setV4(v4);
        return true;
    }
    return ipv6(str, out.raw);
}

bool IPv4Prefix::tryParse(std::string_view str, IPv4Prefix& out)
{
    return ipv4Prefix(str, out.addr, out.prefixLength);
}

bool IPv6Prefix::tryParse(std::string_view str, IPv6Prefix& out)
{
    return ipv6Prefix(str, out.addr, out.prefixLength);
}

bool IPPrefix::tryParse(std::string_view str, IPPrefix& out)
{
    uint32_t v4 = 0;
    if (ipv4Prefix(str, v4, out.prefixLength))
    {
        out.setV4(v4);
        return true;
    }
    return ipv6Prefix(str, out.addr, out.prefixLength);
}

bool IPv4Address::isValid(std::string_view s)
{
    static const std::regex pattern(R"(^(?:(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.){3}(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)$)");
    return std::regex_match(s.begin(), s.end(), pattern);
}

bool IPv6Address::isValid(std::string_view s)
{
    static const std::regex pattern(R"(^(([0-9A-Fa-f]{1,4}:){7}[0-9A-Fa-f]{1,4}|([0-9A-Fa-f]{1,4}:){1,7}:|([0-9A-Fa-f]{1,4}:){1,6}:[0-9A-Fa-f]{1,4}|([0-9A-Fa-f]{1,4}:){1,5}(:[0-9A-Fa-f]{1,4}){1,2}|([0-9A-Fa-f]{1,4}:){1,4}(:[0-9A-Fa-f]{1,4}){1,3}|([0-9A-Fa-f]{1,4}:){1,3}(:[0-9A-Fa-f]{1,4}){1,4}|([0-9A-Fa-f]{1,4}:){1,2}(:[0-9A-Fa-f]{1,4}){1,5}|[0-9A-Fa-f]{1,4}:(:[0-9A-Fa-f]{1,4}){1,6}|:((:[0-9A-Fa-f]{1,4}){1,7}|:))$)");
    return std::regex_match(s.begin(), s.end(), pattern);
}

bool IPAddress::isValid(std::string_view s)
{
    return IPv4Address::isValid(s) || IPv6Address::isValid(s);
}

bool IPv4Prefix::isValid(std::string_view s)
{
    IPv4Prefix p;
    return ipv4Prefix(s, p.addr, p.prefixLength);
}

bool IPv6Prefix::isValid(std::string_view s)
{
    static const std::regex pattern(R"(^(([0-9A-Fa-f]{1,4}:){7}[0-9A-Fa-f]{1,4}|([0-9A-Fa-f]{1,4}:){1,7}:|([0-9A-Fa-f]{1,4}:){1,6}:[0-9A-Fa-f]{1,4}|([0-9A-Fa-f]{1,4}:){1,5}(:[0-9A-Fa-f]{1,4}){1,2}|([0-9A-Fa-f]{1,4}:){1,4}(:[0-9A-Fa-f]{1,4}){1,3}|([0-9A-Fa-f]{1,4}:){1,3}(:[0-9A-Fa-f]{1,4}){1,4}|([0-9A-Fa-f]{1,4}:){1,2}(:[0-9A-Fa-f]{1,4}){1,5}|[0-9A-Fa-f]{1,4}:(:[0-9A-Fa-f]{1,4}){1,6}|:((:[0-9A-Fa-f]{1,4}){1,7}|:))/(12[0-8]|1[01][0-9]|[1-9]?[0-9])$)");
    return std::regex_match(s.begin(), s.end(), pattern);
}

} // namespace types
