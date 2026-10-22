/**
 * @file TokenHash.hpp
 * @brief Compile-time FNV-1a hash used to look up registries, fields and members by name.
 */

#ifndef TOKEN_HASH_HPP
#define TOKEN_HASH_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace utils
{

/**
 * @brief FNV-1a over a name, used to look registries and fields up by string.
 *
 * The tree generator resolves "Ospf::areaType" to a pair of integers at build
 * time by hashing both halves and searching the generated tables, so this must
 * stay a constant expression and must not change: a different hash function
 * would silently renumber every binding in an existing command tree binary.
 */
constexpr uint32_t tokenHash(std::string_view sv)
{
    uint32_t h = 0x811C9DC5;
    for (size_t i = 0; i < sv.size(); ++i)
    {
        h ^= static_cast<uint32_t>(sv[i]);
        h *= 0x01000193;
    }
    return h;
}
} // namespace utils

/// @brief Literal suffix for @ref utils::tokenHash, e.g. `"show"_tok`.
constexpr uint32_t operator""_tok(const char* str, size_t len)
{
    std::string_view sv(str, len);
    return utils::tokenHash(sv);
}

#endif // TOKEN_HASH_HPP
