/**
 * @file Mac.hpp
 * @brief Mac address (Mainly for config parsing)
 * @ingroup TYPES
 */

#ifndef MAC_HPP
#define MAC_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace types
{
struct Mac
{
    Mac() = default;
    Mac(uint64_t m)
        : mac(m)
    {}

    /**
     * @brief Constructs from text, accepting either "H.H.H" or "hh:hh:hh:hh:hh:hh".
     *
     * @warning Leaves the address zero when @p str does not parse; use
     * Mac::tryParse() where a malformed value must be detected.
     */
    explicit Mac(std::string_view str);

    bool operator==(const Mac& other) const
    {
        return mac == other.mac;
    }
    operator uint64_t() const { return mac; }

    /**
     * @brief Reads either "H.H.H" or "hh:hh:hh:hh:hh:hh".
     * @return False, leaving @p out untouched, when @p str does not parse.
     */
    static bool tryParse(std::string_view str, Mac& out);

    /// @brief True when @p str is a well-formed MAC in either spelling.
    static bool isValid(std::string_view str);

    /**
     * @brief The grammar's dotted-hex form ("H.H.H"): three groups of four
     * lowercase hex digits, zero-padded -- the exact spelling the MAC parser
     * reads back unchanged.
     */
    std::string toString() const;

    uint64_t mac;
};
}

namespace std
{
template <>
struct hash<types::Mac>
{
    size_t operator()(const types::Mac& k) const noexcept
    {
        return std::hash<uint64_t>{}(k.mac);
    }
};
}

#endif // MAC_HPP
