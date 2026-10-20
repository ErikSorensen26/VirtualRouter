/**
 * TODO add doxy comment
 */

#ifndef ELEMENT_HPP
#define ELEMENT_HPP

#include <cstdint>
#include <string_view>
#include "utils/TokenHash.hpp"
#include "ElementSchema.gen.hpp"

namespace show
{

enum class Form : uint8_t
{
    LITERAL,
    KEYWORD,
    EXPR
};
 
struct Element
{
    using Type = ElementType;

    static constexpr uint32_t STR_NONE = 0xFFFFFFFFu;
 
    Type type;
    uint32_t attrOff = 0;      ///< First attribute in the attribute section.
    uint32_t childOff = 0;     ///< First child in the element section; children are contiguous.
    uint32_t text = STR_NONE;  ///< Interned text of a TEXT run or a text-only element.
    uint16_t attrSiz = 0;
    uint16_t childSiz = 0;
};

/// @brief One attribute, decoded: a KEYWORD is its token hash, an EXPR the interned body, a LITERAL a number or a string id per the schema's Kind.
struct Attribute
{
    uint32_t key;
    uint32_t value;
    Form form;
    uint8_t reserved[3] = {}; ///< Zeroed so identical attributes are identical bytes.

    constexpr bool is(Attr a) const
    {
        return key == static_cast<uint32_t>(a);
    }
};

/// @brief One compiled show format; sorted by nameHash for a binary search, nameId kept to confirm the match.
struct Format
{
    uint32_t nameHash;
    uint32_t nameId;
    uint32_t root;
};

static_assert(sizeof(Element) == 20);
static_assert(sizeof(Attribute) == 12);
static_assert(sizeof(Format) == 12);
}

#endif
