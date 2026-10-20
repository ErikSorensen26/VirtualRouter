// ElementSchema.hpp: lookups over the tables generated from show.xsd (ElementSchema.gen.hpp).

#ifndef ELEMENT_SCHEMA_HPP
#define ELEMENT_SCHEMA_HPP

#include <optional>
#include <string_view>
#include "Element.hpp"

namespace show
{
struct AttrRule
{
    Kind kind;
    bool required;
    std::optional<std::string_view> defaultText;
};

constexpr const ElementSpec* find(Element::Type type)
{
    for (const ElementSpec& e : tables::kElements)
        if (e.type == type)
            return &e;
    return nullptr;
}

/// @brief True for an element a `cmd` can select: blocks and the entries of a kv or legend.
constexpr bool isSelectable(Element::Type t)
{
    const ElementSpec* e = find(t);
    return e && (e->groups & group::SELECT);
}

constexpr bool allowsChildren(Element::Type parent, Element::Type child)
{
    const ElementSpec* p = find(parent);
    if (!p)
        return false;
    if ((p->content & content::BLOCK) && isBlock(child))
        return true;
    if ((p->content & content::INLINE) && isInline(child))
        return true;
    for (Element::Type c : p->children)
        if (c == child) return true;
    return false;
}

constexpr bool allowsText(Element::Type parent)
{
    const ElementSpec* p = find(parent);
    return p && (p->content & (content::INLINE | content::TEXT));
}

constexpr std::optional<AttrRule> attrRule(Element::Type type, uint32_t key)
{
    const ElementSpec* e = find(type);
    if (!e) return std::nullopt;
    for (const AttrSpec& a : tables::kAttrs)
        if (a.element == type && static_cast<uint32_t>(a.key) == key)
            return AttrRule{a.kind, a.required, a.defaultText};
    for (const GroupAttrSpec& g : tables::kGroupAttrs)
        if ((e->groups & g.group) && static_cast<uint32_t>(g.key) == key)
            return AttrRule{g.kind, false, std::nullopt};
    return std::nullopt;
}

namespace domain
{
template <typename R>
constexpr bool contains(const R& values, uint32_t tok)
{
    for (auto v : values)
        if (static_cast<uint32_t>(v) == tok)
            return true;
    return false;
}
}
}

#endif // ELEMENT_SCHEMA_HPP
