/**
 * @file EnumRegistry.hpp
 * @brief X-macro enum registry: enum declaration plus string conversion and lookup.
 * @ingroup TYPES
 */

#ifndef ENUM_REGISTRY_HPP
#define ENUM_REGISTRY_HPP

#include <array>
#include <string_view>
#include <cstdint>

// INTERNAL HELPER MACROS
#define ENUMREG_ENUM_DECL(name, str)   name,
#define ENUMREG_STRING_DECL(name, str) str,
#define ENUMREG_CASE_DECL(name, str)   case types::hash(str): return Enum::name;

namespace types
{

/**
 * @brief FNV-1a style 64-bit hash of a string, with a starting value that is not the standard offset basis; not cryptographic.
 *
 * Used by DECLARE_ENUM_REGISTRY::fromString to match enum names in constant time.
 *
 * @param str String to hash.
 *
 * @return The hash.
 *
 * @warning fromString() switches on this hash, not the string itself: a
 * collision between two of a given enum's name strings would silently
 * resolve to the wrong enumerator rather than failing. Unchecked at compile
 * time or registration time.
 */
constexpr uint64_t hash(std::string_view str)
{
    uint64_t h = 1469598103934665603ULL;
    for (char c : str)
    {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

} // namespace types

/**
 * @brief Generates an enum plus a Util struct with string conversion and lookup.
 *
 * Usage:
 * #define COMMAND_LIST(X) \
 *     X(SHOW, "show") \
 *     X(CONFIGURE, "configure")
 *
 * DECLARE_ENUM_REGISTRY(Command, COMMAND_LIST)
 *
 * The LIST_MACRO must call X(Name, "string") for every value. The generated
 * enum gains an implicit UNKNOWN sentinel; toString() returns
 * "unknown" for out-of-range values and fromString() returns UNKNOWN on miss.
 */
#define DECLARE_ENUM_REGISTRY(EnumName, LIST_MACRO)                     \
                                                                        \
    enum class EnumName                                                 \
    {                                                                   \
        LIST_MACRO(ENUMREG_ENUM_DECL)                                   \
        UNKNOWN                                                         \
    };                                                                  \
                                                                        \
    struct EnumName##Util                                               \
    {                                                                   \
        using Enum = EnumName;                                          \
                                                                        \
        static constexpr auto strings = std::to_array<std::string_view>(\
        {                                                               \
            LIST_MACRO(ENUMREG_STRING_DECL)                             \
        });                                                             \
                                                                        \
        static constexpr std::string_view toString(Enum value)          \
        {                                                               \
            std::size_t idx = static_cast<std::size_t>(value);          \
            return idx < strings.size() ? strings[idx] : "unknown";     \
        }                                                               \
                                                                        \
        static constexpr Enum fromString(std::string_view str)          \
        {                                                               \
            switch (types::hash(str))                                   \
            {                                                           \
                LIST_MACRO(ENUMREG_CASE_DECL)                           \
                default: return Enum::UNKNOWN;                          \
            }                                                           \
        }                                                               \
                                                                        \
        static constexpr bool isValid(Enum value)                       \
        {                                                               \
            return static_cast<std::size_t>(value) < strings.size();    \
        }                                                               \
    };

#endif // ENUM_REGISTRY_HPP
