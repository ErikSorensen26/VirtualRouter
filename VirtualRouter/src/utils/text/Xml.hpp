/**
 * @file Xml.hpp
 * @brief A small recursive-descent XML reader, with a builder and writer.
 * @ingroup UTILS
 */

#ifndef XML_HPP
#define XML_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
#include <stdexcept>

namespace utils::xml
{
/**
 * @brief One parsed XML element, or one run of text inside mixed content.
 * @ingroup UTILS
 *
 * The XML counterpart to JsonNode: text parses into a tree of these, and a tree can also be built in code through
 * make(), setAttr() and push(), then written back to text with dump(). As with JsonNode, an element owns its
 * children by value and copies every string it parses, so the tree outlives the text it came from.
 *
 * A node with an empty @ref element is a text node: only its @ref text is meaningful. Every other node is an
 * element, whose content is @ref text followed by @ref children, always in that order: the parser puts the text
 * before the first child element into @c text and every later run of text into a text node among the children, so
 * mixed content such as `<row>Up <field ref="a"/> of <field ref="b"/></row>` keeps its interleaving. A text-only
 * element therefore lands entirely in @c text, with no children.
 *
 * A run of text that is only whitespace and contains a line break is treated as indentation and dropped by the
 * parser. Whitespace-only runs without a line break are kept, so the single space in `<a/> <b/>` survives. Anything
 * else is kept verbatim; wrap text in CDATA to force it through untouched.
 */
struct Element
{
    std::string element;                                         ///< Tag name; empty for a text node.
    std::vector<std::pair<std::string, std::string>> attributes; ///< Name/value pairs in document order.
    std::string text;                                            ///< Decoded text; leading content on an element.
    std::vector<Element> children;                               ///< Child elements and later text runs, in order.

    /**
     * @brief Tells whether this node is a text run rather than an element.
     *
     * A text node is distinguished only by an empty @c element; it carries no tag, no attributes and no children,
     * and only @c text is meaningful on it.
     *
     * @return True for a text node, false for every tagged element (even one with no content of its own).
     */
    bool isText() const { return element.empty(); }

    /**
     * @brief Counts this element's children.
     *
     * Only @ref children is counted; the leading @ref text is separate and has no index of its own, so a
     * text-only element reports 0 even though it has content.
     *
     * @return Number of children, 0 for a leaf or a text-only element.
     */
    size_t size() const
    {
        return children.size();
    }

    /**
     * @brief The i-th child, by position.
     * @throws std::out_of_range when @p i is past the last child.
     */
    const Element& at(size_t i) const
    {
        if (i >= children.size())
            throw std::out_of_range("utils::xml::Element: child ordinal out of range");
        return children[i];
    }

    /**
     * @brief The i-th child, by position, for modification.
     * @throws std::out_of_range when @p i is past the last child.
     */
    Element& at(size_t i)
    {
        if (i >= children.size())
            throw std::out_of_range("utils::xml::Element: child ordinal out of range");
        return children[i];
    }

    /**
     * @brief The i-th child, by position; the operator form of at().
     *
     * @param i Index of the child, from 0 to size() - 1.
     * @return The child.
     *
     * @throws std::out_of_range when @p i is at or past size().
     */
    const Element& operator[](size_t i) const
    {
        return children.at(i);
    }

    /**
     * @brief Lets `for (const Element& child : element)` walk the children in document order.
     * @return An iterator to the first child; equal to end() when there are none.
     */
    std::vector<Element>::const_iterator begin() const { return children.begin(); }

    /**
     * @brief The end of the const child range begin() starts.
     * @return An iterator one past the last child.
     */
    std::vector<Element>::const_iterator end() const { return children.end(); }

    /**
     * @brief Lets `for (Element& child : element)` walk and modify the children in document order.
     * @return An iterator to the first child; equal to end() when there are none.
     */
    std::vector<Element>::iterator begin() { return children.begin(); }

    /**
     * @brief The end of the mutable child range begin() starts.
     * @return An iterator one past the last child.
     */
    std::vector<Element>::iterator end() { return children.end(); }

    /**
     * @brief Looks up an attribute by name, without throwing.
     *
     * Attributes are scanned linearly; elements carry only a handful.
     *
     * @param name Attribute name.
     * @return The value, or nullptr when absent. Valid only as long as this
     *         element is and its attributes are not added to.
     */
    const std::string* attr(std::string_view name) const
    {
        for (const auto& [k, v] : attributes)
            if (k == name) return &v;
        return nullptr;
    }

    /**
     * @brief Starts a new element to build up in code.
     *
     * The returned element has @p tag as its name and nothing else: no attributes, text or children. Chain
     * setAttr(), setText() and push() on it to fill it in, or assign into its fields directly.
     *
     * @param tag The element's tag name.
     * @return The empty element.
     */
    static Element make(std::string_view tag) { Element e; e.element = tag; return e; }

    /**
     * @brief Builds a standalone text node.
     *
     * Used to interleave literal text with element children when building a tree in code, the way the parser
     * does for mixed content read from a document.
     *
     * @param v The text, copied into the node.
     * @return A node with an empty @c element and @c text set to a copy of @p v.
     */
    static Element textNode(std::string_view v) { Element e; e.text = v; return e; }

    /**
     * @brief Sets one attribute, adding it if it is not already present.
     *
     * Scans the existing attributes for @p name; if found, its value is overwritten in place, otherwise a new
     * attribute is appended. The result either way is that the element carries exactly one attribute called
     * @p name, holding @p value.
     *
     * @param name  Attribute name.
     * @param value New value.
     * @return This element, for chaining further calls.
     */
    Element& setAttr(std::string_view name, std::string_view value) &
    {
        for (auto& [k, v] : attributes)
            if (k == name) { v = value; return *this; }
        attributes.emplace_back(name, value);
        return *this;
    }

    /**
     * @brief Same as setAttr(), for a temporary.
     *
     * Lets a chain such as `Element::make("a").setAttr(...).setAttr(...)` move the element along instead of
     * copying it at each step.
     *
     * @param name  Attribute name.
     * @param value New value.
     * @return This element, moved, for chaining further calls.
     */
    Element&& setAttr(std::string_view name, std::string_view value) && { setAttr(name, value); return std::move(*this); }

    /**
     * @brief Replaces the leading text, written before any children.
     *
     * Overwrites whatever text was set before, including by the parser; there is only one leading-text slot per element.
     *
     * @param txt The new leading text.
     * @return This element, for chaining further calls.
     */
    Element& setText(std::string_view txt) & { text = txt; return *this; }

    /**
     * @brief Same as setText(), for a temporary; see setAttr()'s rvalue overload for why.
     *
     * @param txt The new leading text.
     * @return This element, moved, for chaining further calls.
     */
    Element&& setText(std::string_view txt) && { setText(txt); return std::move(*this); }

    /**
     * @brief Appends a child.
     *
     * @param child An element to nest, or a textNode() to interleave literal text among the children.
     * @return This element, for chaining further calls.
     */
    Element& push(Element child) & { children.push_back(std::move(child)); return *this; }

    /**
     * @brief Same as push(), for a temporary; see setAttr()'s rvalue overload for why.
     *
     * @param child An element to nest, or a textNode() to interleave literal text among the children.
     * @return This element, moved, for chaining further calls.
     */
    Element&& push(Element child) && { children.push_back(std::move(child)); return std::move(*this); }

    /**
     * @brief Serializes this element to XML text, without an XML declaration.
     * @param indent Spaces per level; negative writes everything on one line.
     *        Elements holding text are always written inline, since indenting
     *        them would change their content.
     * @return The XML text.
     */
    std::string dump(int indent = -1) const;
};

/**
 * @brief Parses XML text into an element tree.
 *
 * Anything malformed throws; there is no partially built tree.
 *
 * Known deviations from the spec:
 * - DOCTYPE and other markup declarations are rejected rather than parsed, so
 *   only the five predefined entities and numeric references exist.
 * - Attribute values are not whitespace-normalised; a literal tab or newline in
 *   one is kept as is.
 * - Namespaces are not resolved; a prefixed name like `a:b` is just a name.
 * - Encoding declarations are ignored; the text is taken to be UTF-8.
 *
 * @param text A complete XML document.
 * @return The root element; @p text may go away immediately afterwards.
 * @throws std::runtime_error on malformed input, naming the byte offset.
 */
Element parse(std::string_view text);

/**
 * @brief Reads a file and parses it as XML.
 *
 * @param path The file to read.
 * @return The root element.
 * @throws std::runtime_error if the file cannot be opened, ends early, or does not parse.
 */
Element load(const std::string& path);
}

#endif // XML_HPP
