/**
 * @file FormatNode.hpp
 * @brief A cursor over one element of a compiled show format.
 * @ingroup COMMAND_SHOW_NODES
 */

#ifndef FORMAT_NODE_HPP
#define FORMAT_NODE_HPP

#include "command/show/Formats.h"

namespace show
{
/**
 * @brief An element of a compiled format paired with the Formats that resolve its text, attributes and children.
 * @ingroup COMMAND_SHOW_NODES
 *
 * A Node is what the interpreter and the show compiler's checks actually walk: an Element record on its own holds
 * only offsets, and a Node turns those offsets into text, attributes and child Nodes through the Formats it is paired
 * with. It is a view, not a container: copying a Node copies the two pointers, not the format, so making one is cheap
 * and passing one by value is normal. Both the element and the Formats it borrows must outlive the Node.
 *
 * Default-constructed, a Node is invalid: every accessor except valid() and operator bool() is then undefined to call.
 */
class Node
{
public:
    /// @brief An invalid node, carrying neither an element nor a Formats.
    Node() = default;

    /**
     * @brief A node over one element of a format.
     *
     * @param f The Formats the element was compiled into; borrowed, must outlive the node.
     * @param e The element; borrowed, must outlive the node.
     */
    Node(const Formats& f, const Element& e) : formats(&f), elem(&e) {}

    /// @brief Tells whether the node carries an element, as opposed to being default-constructed.
    bool valid() const { return elem != nullptr; }

    /// @brief Lets a node be tested directly in a condition, such as `if (n)`, instead of calling valid().
    explicit operator bool() const { return valid(); }

    /// @brief The compiled Element record this node is a view of; its offsets are what text(), attributes() and at() resolve.
    const Element& element() const { return *elem; }

    /// @brief The element's type, such as a section, a table or a text run.
    Element::Type type() const { return elem->type; }

    /**
     * @brief The element's own text.
     *
     * Holds something only for a text run or an element whose content is text only; every other element's text() is empty.
     *
     * @return The text, valid for the life of the underlying Formats.
     */
    std::string_view text() const { return formats->text(*elem); }

    /**
     * @brief Finds one attribute of the element by its key.
     *
     * @param key The attribute to look for, such as Attr::LABEL.
     * @return The attribute, or null when the element does not carry it.
     */
    const Attribute* attribute(Attr key) const { return formats->attribute(*elem, key); }

    /// @brief Every attribute of the element, sorted by key.
    std::span<const Attribute> attributes() const { return formats->attributes(*elem); }

    /**
     * @brief Looks up an interned string by id, such as an attribute's value.
     *
     * @param id A string id taken from this element or one of its attributes.
     * @return The text, valid for the life of the underlying Formats.
     */
    std::string_view str(uint32_t id) const { return formats->str(id); }

    /// @brief Number of children this element has, which is also the valid range of indices for at().
    size_t size() const { return elem->childSiz; }

    /**
     * @brief The child at a position.
     *
     * @param i Index of the child, from 0 to size() - 1.
     * @return The child as a node over the same Formats.
     */
    Node at(size_t i) const { return Node(*formats, formats->children(*elem)[i]); }

    /// @brief A forward iterator over an element's children, used by the range-for in `for (Node c : n)`.
    class Iterator
    {
    public:
        Iterator(const Formats* f, const Element* e) : formats(f), elem(e) {}
        Node operator*() const { return Node(*formats, *elem); }
        Iterator& operator++() { ++elem; return *this; }
        bool operator!=(const Iterator& o) const { return elem != o.elem; }
    private:
        const Formats* formats;
        const Element* elem;
    };

    /// @brief The first child, as the start of a range-for.
    Iterator begin() const { return Iterator(formats, formats->children(*elem).data()); }

    /// @brief One past the last child, as the end of a range-for.
    Iterator end() const { return Iterator(formats, formats->children(*elem).data() + elem->childSiz); }

private:
    const Formats* formats = nullptr; ///< The format the element was compiled into; null for an invalid node.
    const Element* elem = nullptr;    ///< The element itself; null for an invalid node.
};
}

#endif // FORMAT_NODE_HPP
