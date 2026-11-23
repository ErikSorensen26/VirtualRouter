/**
 * @file Mac.h
 * @brief A MAC address, used chiefly for config parsing and display.
 * @ingroup TYPES
 */

#ifndef MAC_HPP
#define MAC_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "utils/text/TextAnnotations.hpp" // IWYU pragma: keep

namespace types
{
/// @brief A 48-bit MAC address held in the low bytes of a uint64_t; converts to and from that integer.
struct Mac
{
    Mac() = default;
    Mac(uint64_t m)
        : mac(m)
    {}

    /**
     * @brief Constructs from text, accepting either "H.H.H" or "hh:hh:hh:hh:hh:hh".
     *
     * @param str MAC text.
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
     *
     * @param str MAC text.
     * @param out Receives the address.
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
    [[= utils::ToString{}]] std::string toString() const;

    /// @brief The length of toString()'s dotted-hex text ("hhhh.hhhh.hhhh", 14 characters), without making it.
    [[= utils::Size{}]] constexpr size_t size() const noexcept { return 14; }

    /// @brief Raw 48-bit address in the low bytes. @c Mac() leaves this uninitialized, unlike the sibling IP address types, which zero it.
    uint64_t mac;
};
static_assert(utils::SelfFormatted<Mac>);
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
