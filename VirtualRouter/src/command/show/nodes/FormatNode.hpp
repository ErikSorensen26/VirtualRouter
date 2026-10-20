/**
 * TODO add doxy comment
 */

#ifndef FORMAT_NODE_HPP
#define FORMAT_NODE_HPP

#include "command/show/Formats.h"

namespace show
{
class Node
{
public:
    Node() = default;
    Node(const Formats& f, const Element& e) : formats(&f), elem(&e) {}

    bool valid() const { return elem != nullptr; }
    explicit operator bool() const { return valid(); }

    const Element& element() const { return *elem; }

    Element::Type type() const { return elem->type; }

    std::string_view text() const { return formats->text(*elem); }

    const Attribute* attribute(Attr key) const { return formats->attribute(*elem, key); }

    std::span<const Attribute> attributes() const { return formats->attributes(*elem); }

    std::string_view str(uint32_t id) const { return formats->str(id); }

    size_t size() const { return elem->childSiz; }

    Node at(size_t i) const { return Node(*formats, formats->children(*elem)[i]); }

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

    Iterator begin() const { return Iterator(formats, formats->children(*elem).data()); }
    Iterator end() const { return Iterator(formats, formats->children(*elem).data() + elem->childSiz); }

private:
    const Formats* formats = nullptr;
    const Element* elem = nullptr;
};
}

#endif // FORMAT_NODE_HPP
