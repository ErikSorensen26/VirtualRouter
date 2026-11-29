/**
 * @file InterfaceType.hpp
 * @brief Enumeration and conversion functions for interface types (Ethernet, Loopback, Tunnel, etc.).
 * @ingroup INTERFACE_CONFIGS
 */

#ifndef INTERFACE_TYPE_HPP
#define INTERFACE_TYPE_HPP

#include <string>
#include <string_view>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <array>
#include <iterator>

#include "utils/text/TextAnnotations.hpp" // IWYU pragma: keep

namespace interface
{
#define INTERFACE_TYPE_FIRST(X) X(ETHERNET, "Ethernet")

#define INTERFACE_TYPE_REST(X) \
    X(FAST_ETHERNET,        "FastEthernet") \
    X(GIGABIT_ETHERNET,     "GigabitEthernet") \
    X(LOOPBACK,             "Loopback") \
    X(PORT_CHANNEL,         "PortChannel") \
    X(TUNNEL,               "Tunnel") \
    X(VIRTUAL_TEMPLATE,     "Virtual-Template") \
    X(VLAN,                 "Vlan")


/**
 * @enum InterfaceType
 * @brief Enumeration of all supported interface types.
 * @ingroup INTERFACE_CONFIGS
 *
 * Defines the complete set of interface types supported by the router:
 * physical Ethernet types (with speed variants), logical types (Loopback, Tunnel, VLAN),
 * and aggregate types (Port-Channel). Used throughout the system to determine interface
 * behavior, display naming, and capabilities.
 */
enum class InterfaceType : uint8_t
{
#define X(name, str) name,
    INTERFACE_TYPE_FIRST(X)
    INTERFACE_TYPE_REST(X)
#undef X
    UNDEFINED
};

/**
 * @brief Lookup table mapping each @ref InterfaceType enumerator to its CLI string.
 *
 * Indexed by the underlying `uint8_t` value of @ref InterfaceType. Each entry holds
 * the canonical CLI name (e.g. `"GigabitEthernet"`, `"Loopback"`). Do not index at
 * or beyond `InterfaceType::UNDEFINED`.
 */
constexpr const char* InterfaceTypeLabels[] = {
#define X(name, str) str,
    INTERFACE_TYPE_FIRST(X)
    INTERFACE_TYPE_REST(X)
#undef X
};

/**
 * @enum StateChange
 * @brief Represents interface up/down state changes.
 */
enum class StateChange : uint8_t
{
    /* --- System --- */
    IF_READY,
    IF_DOWN
};

/**
 * @enum IPEvent
 * @brief Represents interface IP address events, IPv4 and IPv6.
 */
enum class IPEvent : uint8_t
{
    /* --- IPv4 (simple) --- */
    IPV4_READY,
    IPV4_DEL,
    IPV4_SECONDARY_READY,
    IPV4_SECONDARY_DEL,
    IPV4_CONFLICT,
    /* --- IPv6 (specific) --- */
    IPV6_LL_READY,
    IPV6_LL_DEL,
    IPV6_LL_CONFLICT,
    IPV6_READY,
    IPV6_DEL,
    IPV6_CONFLICT
};

/**
 * @brief Converts a CLI string to InterfaceType enum.
 *
 * Maps CLI command strings (e.g., "Ethernet", "FastEthernet") to the corresponding
 * enum value. Case-sensitive matching against standard CLI naming conventions.
 *
 * @param str CLI interface type string.
 * @return InterfaceType enum value, or UNDEFINED if not recognized.
 *
 * @see getInterfaceType(InterfaceType)
 */
inline static InterfaceType getInterfaceType(std::string_view str)
{
    for (size_t i = 0; i < std::size(InterfaceTypeLabels); ++i)
    {
        if (str == InterfaceTypeLabels[i])
            return static_cast<InterfaceType>(i);
    }
    return InterfaceType::UNDEFINED;
}

/**
 * @brief Converts InterfaceType enum to a CLI string.
 *
 * Maps enum values back to their CLI representation for display, logging, and configuration output.
 *
 * @param type InterfaceType enum value.
 * @return CLI string (e.g., "Ethernet", "FastEthernet"), or empty string for UNDEFINED.
 *
 * @see getInterfaceType(const std::string&)
 */
inline static std::string getInterfaceType(const InterfaceType type)
{
    size_t idx = static_cast<size_t>(type);
    return (idx < std::size(InterfaceTypeLabels))
        ? InterfaceTypeLabels[idx] : std::string{};
}

/**
 * @brief Encodes an interface type and fractional interface number into a 32-bit key.
 *
 * The upper 8 bits carry the @ref InterfaceType, biased by one; the lower 24 bits hold the
 * interface number scaled by 256 (to represent sub-interface fractions like
 * GigabitEthernet0/0.1). The result is suitable for use as an unordered-map
 * key or as a stable interface identifier passed between subsystems.
 *
 * @param type  Interface type to encode.
 * @param id    Interface number, including fractional sub-interface component.
 * @return 32-bit key with the biased type in bits [31:24] and fixed-point id in bits [23:0].
 */
inline uint32_t encodeInterfaceKey(InterfaceType type, float id)
{
    uint8_t typeEncoded = static_cast<uint8_t>(type);
    float clamped = std::max(0.0f, std::min(id, 65535.256f));
    uint32_t fixed = static_cast<uint32_t>(clamped * 256.0f);
    fixed &= 0x00FFFFFF;
    return ((static_cast<uint32_t>(typeEncoded) + 1) << 24) | fixed;
}

/**
 * @brief Decodes a 32-bit key back into its interface type and fractional interface number.
 *
 * Reverses the encoding produced by @ref encodeInterfaceKey: extracts the
 * @ref InterfaceType from bits [31:24], undoing the bias, and reconstructs the fixed-point
 * interface number from bits [23:0].
 *
 * @param key  32-bit encoded interface key.
 * @return     Pair of `{InterfaceType, float id}`.
 *
 * @see encodeInterfaceKey
 */
inline std::pair<InterfaceType, float> decodeInterfaceKey(uint32_t key)
{
    InterfaceType type = static_cast<InterfaceType>(static_cast<uint8_t>(((key >> 24) & 0xFF) - 1));
    uint32_t fixed = key & 0x00FFFFFF;
    float id = static_cast<float>(fixed) / 256.0f;
    return { type, id };
}


/**
 * @brief Compact, hashable identifier for a logical interface.
 * @ingroup INTERFACE_CONFIGS
 *
 * Packs an @ref InterfaceType and a floating-point interface number into a
 * single 32-bit integer via @ref encodeInterfaceKey. The result is trivially
 * copyable and directly usable as an `unordered_map` key (a `std::hash`
 * specialisation is provided in `namespace std`).
 */
struct InterfaceKey
{
    InterfaceKey() = default;

    /**
     * @brief Constructs a key from an interface type and sub-interface number.
     *
     * Encodes both fields into a single 32-bit integer via @c encodeInterfaceKey
     * so the key is trivially hashable and copyable.
     *
     * @param type Interface type (Ethernet, Loopback, etc.).
     * @param id   Sub-interface number, including fractional part for sub-interfaces.
     */
    InterfaceKey(InterfaceType type, float id)
        : id(encodeInterfaceKey(type, id))
    {}

    /**
     * @brief Constructs a key directly from an already-encoded 32-bit value.
     *
     * Used when round-tripping a key that was previously stored as a uint32_t
     * (e.g. in a config registry or on-wire format).
     *
     * @param ifaceId Pre-encoded interface key integer.
     */
    InterfaceKey(uint32_t ifaceId)
        : id(ifaceId)
    {}

    /**
     * @brief Constructs from the grammar's two tokens: type keyword and number.
     *
     * @param typeStr Interface type keyword.
     * @param idStr Interface number.
     *
     * @warning Leaves the key zero when either token does not parse; use
     * cli::utils::extractInterfaceId() where a malformed value must be detected.
     */
    InterfaceKey(std::string_view typeStr, std::string_view idStr);

    /**
     * @brief Constructs from the single space-joined spelling @ref toString emits.
     *
     * @param str Type and number joined by one space.
     *
     * @warning Leaves the key zero when @p str does not parse.
     */
    explicit InterfaceKey(std::string_view str);

    /// @brief Returns true if both keys encode the same interface type and number.
    bool operator==(const InterfaceKey& k) const noexcept
    {
        return k.getId() == id;
    }

    /// @brief Returns the raw 32-bit encoded value.
    uint32_t getId() const { return id; }

    /**
     * @brief Decodes the key into its component type and interface number.
     * @see decodeInterfaceKey
     */
    std::pair<InterfaceType, float> decode() const { return decodeInterfaceKey(id); }

    /**
     * @brief The key's two CLI tokens -- type keyword and number -- joined by one space.
     *
     * The grammar reads an interface name as two tokens ("GigabitEthernet",
     * "0.1"), not one concatenated word, so a caller places this wherever
     * those two tokens belong in its line rather than assuming they are the
     * whole of it.
     *
     * The number is fixed-point at 1/256 (see @ref encodeInterfaceKey);
     * printed with trailing zeros trimmed so a whole-number interface reads
     * "1", not "1.000000", and a sub-interface reads "1.1" rather than
     * "1.100000".
     *
     * @return The two tokens as one string.
     */
    [[= utils::ToString{}]] std::string toString() const;

    /// @brief The length of toString()'s text, counted from the key's integer form where the number is whole.
    [[= utils::Size{}]] size_t size() const noexcept;

private:
    /// @brief size() of a key whose number is not a whole number, spelled; out of line.
    [[gnu::noinline]] size_t spelledSize() const { return toString().size(); }

    uint32_t id;
};
static_assert(utils::SelfFormatted<InterfaceKey>);

inline InterfaceKey::InterfaceKey(std::string_view typeStr, std::string_view idStr)
    : id(0)
{
    InterfaceType type = getInterfaceType(typeStr);
    if (type == InterfaceType::UNDEFINED) return;

    float num = 0.0f;
    auto [ptr, ec] = std::from_chars(idStr.data(), idStr.data() + idStr.size(), num);
    if (ec != std::errc{} || ptr != idStr.data() + idStr.size()) return;

    id = encodeInterfaceKey(type, num);
}

inline InterfaceKey::InterfaceKey(std::string_view str)
    : InterfaceKey(str.substr(0, str.find(' ')),
                   str.find(' ') == std::string_view::npos
                       ? std::string_view{}
                       : str.substr(str.find(' ') + 1))
{}

[[gnu::always_inline]] inline size_t InterfaceKey::size() const noexcept
{
    // toString() prints the label, one space and the number fixed-point at 1/256 with trailing zeros trimmed. The
    // decoded number is integral exactly when those bits are a multiple of 256, and its whole part fits 16 bits.
    static constexpr auto labelLengths = []
    {
        std::array<uint32_t, std::size(InterfaceTypeLabels)> out{};
        for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<uint32_t>(std::string_view(InterfaceTypeLabels[i]).size());
        return out;
    }();

    const uint32_t fixed = id & 0x00FFFFFFu;
    if ((fixed & 0xFFu) != 0) return spelledSize();

    const size_t idx = static_cast<uint8_t>(((id >> 24) & 0xFFu) - 1u);
    const size_t label = idx < labelLengths.size() ? labelLengths[idx] : 0;
    const uint32_t number = fixed >> 8;
    return label + 1 + 1 + (number >= 10) + (number >= 100) + (number >= 1000) + (number >= 10000);
}

inline std::string InterfaceKey::toString() const
{
    auto [type, num] = decode();
    std::string out = getInterfaceType(type);
    out.push_back(' ');

    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.6f", static_cast<double>(num));
    std::string_view digits(buf);
    size_t end = digits.find_last_not_of('0');
    if (end != std::string_view::npos && digits[end] == '.') --end;
    out += digits.substr(0, end + 1);
    return out;
}
} // namespace interface

namespace std
{
/**
 * @brief `std::hash` specialisation for @ref interface::InterfaceKey.
 *
 * Delegates to `std::hash<uint32_t>` on the raw encoded key value, making
 * `InterfaceKey` directly usable in `std::unordered_map` and
 * `std::unordered_set` without a custom hash argument.
 */
template<>
struct hash<interface::InterfaceKey>
{
    size_t operator()(const interface::InterfaceKey& key) const noexcept
    {
        return std::hash<uint32_t>()(key.getId());
    }
};
}

#endif // INTERFACE_TYPE_HPP
