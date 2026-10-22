/**
 * @file Element.hpp
 * @brief The packed element, attribute and format records a compiled show format is made of.
 * @ingroup COMMAND_SHOW_NODES
 */

/**
 * @defgroup COMMAND_SHOW_NODES Show Format Nodes
 * @ingroup COMMAND_SHOW
 * @brief The on-disk records of a show format and the schema and condition language that describe them.
 */

#ifndef ELEMENT_HPP
#define ELEMENT_HPP

#include <cstdint>
#include <string_view>
#include "utils/TokenHash.hpp"
#include "ElementSchema.gen.hpp"

namespace show
{
/**
 * @brief How the value of a compiled attribute was written in the XML, which decides how @c Attribute::value is read.
 * @ingroup COMMAND_SHOW_NODES
 */
enum class Form : uint8_t
{
    LITERAL, ///< Taken as written: a number (a boolean is 0 or 1, a character is its code) or the id of an interned string.
    KEYWORD, ///< One of the schema's keywords, stored as the token hash of the keyword.
    EXPR     ///< A `${...}` expression, stored as the id of the interned text between the braces.
};

/**
 * @brief One element of a compiled show format.
 * @ingroup COMMAND_SHOW_NODES
 *
 * The record is 20 bytes and holds no pointers: an element's attributes and children are runs of consecutive records
 * in the binary's attribute and element sections, named by an offset and a count. Identical runs are stored once and
 * shared, even between formats, so two elements can point at the same children. A count of 0 means none, and the
 * offset is then 0 and meaningless.
 *
 * Elements are read through show::Node, which pairs an element with the Formats that can resolve its offsets.
 */
struct Element
{
    using Type = ElementType;

    /// The id that means "no string"; it has the same value as command::StringPool::NONE.
    static constexpr uint32_t STR_NONE = 0xFFFFFFFFu;

    Type type;                 ///< What kind of element this is, such as a section, a table or a text run.
    uint32_t attrOff = 0;      ///< Index in the attribute section of the first attribute.
    uint32_t childOff = 0;     ///< Index in the element section of the first child; the children are consecutive.
    uint32_t text = STR_NONE;  ///< Id of the interned text of a text run or a text-only element; STR_NONE for any other element.
    uint16_t attrSiz = 0;      ///< Number of attributes.
    uint16_t childSiz = 0;     ///< Number of children.
};

/**
 * @brief One attribute of a compiled element, with its value already parsed.
 * @ingroup COMMAND_SHOW_NODES
 *
 * The compiler checks every attribute against the schema and stores the result here, so the interpreter never parses
 * attribute text. How @c value is read depends on @c form and on the attribute's schema Kind: for Form::LITERAL it is a
 * number or a string id, for Form::KEYWORD the token hash of the keyword, and for Form::EXPR the id of the
 * expression text. An element's attributes are sorted by @c key, so one is found by binary search.
 */
struct Attribute
{
    uint32_t key;             ///< Token hash of the attribute's name; compare with is().
    uint32_t value;           ///< The parsed value, read according to @c form.
    Form form;                ///< How @c value is to be read.
    uint8_t reserved[3] = {}; ///< Zeroed padding, so that identical attributes are identical bytes and their runs can be shared.

    /**
     * @brief Tells whether this is a given attribute.
     *
     * @param a The attribute to test for, such as Attr::LABEL.
     * @return True when @c key is the hash of @p a.
     */
    constexpr bool is(Attr a) const
    {
        return key == static_cast<uint32_t>(a);
    }
};

/**
 * @brief The entry for one compiled show format in the format table.
 * @ingroup COMMAND_SHOW_NODES
 *
 * The table is sorted by @c nameHash so a format is found by binary search. Two names can in principle hash alike, so
 * a match is confirmed by comparing the real name, and the compiler refuses to build a binary in which two formats do.
 */
struct Format
{
    uint32_t nameHash; ///< Token hash of the format's name, which is its file name without the extension.
    uint32_t nameId;   ///< Id of the interned name, kept to confirm a match.
    uint32_t root;     ///< Index in the element section of the format's root element.
};

static_assert(sizeof(Element) == 20);
static_assert(sizeof(Attribute) == 12);
static_assert(sizeof(Format) == 12);
}

#endif // ELEMENT_HPP
