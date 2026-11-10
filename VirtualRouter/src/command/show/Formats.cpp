// Formats.cpp

#include "Formats.h"
#include "utils/TokenHash.hpp"

#include <algorithm>

namespace show
{
const Element* Formats::find(std::string_view name) const
{
    const std::span<const Format> all = image->formats();
    const uint32_t hash = utils::tokenHash(name);

    auto it = std::lower_bound(all.begin(), all.end(), hash,
        [](const Format& f, uint32_t h) { return f.nameHash < h; });

    // The name check guards against a hash that matches a different format.
    if (it == all.end() || it->nameHash != hash || image->str(it->nameId) != name)
        return nullptr;

    return &image->elements()[it->root];
}

// Hash-only lookup, for a caller that only has showFormatHash() and not the name.
const Element* Formats::find(uint32_t nameHash) const
{
    const std::span<const Format> all = image->formats();

    auto it = std::lower_bound(all.begin(), all.end(), nameHash,
        [](const Format& f, uint32_t h) { return f.nameHash < h; });

    if (it == all.end() || it->nameHash != nameHash)
        return nullptr;

    return &image->elements()[it->root];
}

const Attribute* Formats::attribute(const Element& e, Attr key) const
{
    const std::span<const Attribute> attrs = attributes(e);
    const uint32_t k = static_cast<uint32_t>(key);

    auto it = std::lower_bound(attrs.begin(), attrs.end(), k,
        [](const Attribute& a, uint32_t want) { return a.key < want; });

    return (it != attrs.end() && it->key == k) ? &*it : nullptr;
}
}
