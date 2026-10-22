/**
 * @file ElementSchema.hpp
 * @brief Lookups over the tables generated from show.xsd (ElementSchema.gen.hpp).
 * @ingroup COMMAND_SHOW_NODES
 */

#ifndef ELEMENT_SCHEMA_HPP
#define ELEMENT_SCHEMA_HPP

#include <optional>
#include <string_view>
#include "Element.hpp"

namespace show
{
/**
 * @brief What the schema says about one attribute on one element type.
 * @ingroup COMMAND_SHOW_NODES
 *
 * Returned by attrRule() for an attribute the element accepts; the show compiler uses it to parse the attribute's
 * text, to refuse a missing required attribute, and to leave out an attribute that was written at its default value.
 */
struct AttrRule
{
    Kind kind;                                  ///< How the attribute's text is parsed and checked, such as a count, a colour or an expression.
    bool required;                              ///< True when an element of this type must carry the attribute.
    std::optional<std::string_view> defaultText; ///< The value the attribute has when absent; an attribute written with exactly this text is not stored.
};

/**
 * @brief Finds the schema entry of an element type.
 *
 * The entry names the element, the attribute groups it takes, what content it may hold and which children it
 * names explicitly. A linear search over the generated table, which is small; usable at compile time.
 *
 * @param type The element type to look up.
 * @return The entry, or null when the type is not in the schema.
 */
constexpr const ElementSpec* find(Element::Type type)
{
    for (const ElementSpec& e : tables::kElements)
        if (e.type == type)
            return &e;
    return nullptr;
}

/**
 * @brief Tells whether an element may carry a `cmd` attribute.
 *
 * A `cmd` names words the user may type after the show action, such as `neighbors`. Once words have been typed, the
 * interpreter shows only the selectable elements that carry a matching `cmd` or contain one, which is how a single
 * format serves several commands. The attribute is accepted on the block elements and on the entries of a key/value
 * block or a legend, which are the elements in the schema's SELECT group.
 *
 * @param t The element type.
 * @return True when elements of type @p t are in the SELECT group. False for an unknown type.
 */
constexpr bool isSelectable(Element::Type t)
{
    const ElementSpec* e = find(t);
    return e && (e->groups & group::SELECT);
}

/**
 * @brief Tells whether one element type may sit directly inside another.
 *
 * A child is allowed when the parent takes block content and the child is a block element, when the parent takes
 * inline content and the child is an inline element, or when the parent lists the child explicitly. Text between
 * elements is a separate question, answered by allowsText().
 *
 * @param parent The enclosing element type.
 * @param child  The element type that would sit inside it.
 * @return True when the schema allows it. False when @p parent is not in the schema.
 */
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

/**
 * @brief Tells whether an element may contain text.
 *
 * Text is allowed in elements whose content is inline (text mixed with inline elements) or text only.
 *
 * @param parent The enclosing element type.
 * @return True when text may appear inside it. False when @p parent is not in the schema.
 */
constexpr bool allowsText(Element::Type parent)
{
    const ElementSpec* p = find(parent);
    return p && (p->content & (content::INLINE | content::TEXT));
}

/**
 * @brief Looks up the rule for one attribute of one element type.
 *
 * An attribute is accepted either because the element's own entry lists it, or because the element belongs to an
 * attribute group that includes it (for example every element in the COND group takes `if`, `unless`, `if-cmd` and
 * `unless-cmd`). The element's own entry is checked first.
 *
 * @param type The element type.
 * @param key  Token hash of the attribute's name.
 * @return The rule, or nullopt when the element does not accept the attribute or the type is not in the schema.
 *         An attribute that comes from a group is never required and has no default.
 */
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
/**
 * @brief Tells whether a keyword is one of the values an attribute may take.
 *
 * The generated tables list the keywords of each keyword-valued attribute (colours, alignments, and so on) as
 * ranges of enumerators whose values are token hashes of the keyword text.
 *
 * @tparam R A range whose elements convert to uint32_t, such as one of the generated `k...` arrays.
 * @param values The keywords the attribute accepts.
 * @param tok    Token hash of the keyword as written.
 * @return True when some element of @p values equals @p tok.
 */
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
