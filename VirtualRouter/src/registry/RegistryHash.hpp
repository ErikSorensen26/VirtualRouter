/**
 * TODO add doxy comment
 */

#ifndef REGISTRY_HASH_HPP
#define REGISTRY_HASH_HPP

#include <string_view>
#include <cstdint>

namespace registry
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
}

#endif // REGISTRY_HASH_HPP
