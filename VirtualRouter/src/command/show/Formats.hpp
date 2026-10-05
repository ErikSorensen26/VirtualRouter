// Formats.hpp: the compiled show formats, read in place from an image another object owns; walking one allocates nothing.

#ifndef SHOW_FORMATS_HPP
#define SHOW_FORMATS_HPP

#include <span>
#include <string_view>

#include "command/Image.hpp"
#include "nodes/Element.hpp"

namespace show
{
class Formats
{
public:
    explicit Formats(const command::Image& image) : image(&image) {}

    /// @brief Number of compiled formats.
    size_t size() const { return image->formats().size(); }

    /// @brief The root element of the format named @p name; null when there is none.
    const Element* find(std::string_view name) const;

    /// @brief The format's name, e.g. "interface".
    std::string_view name(const Format& f) const { return image->str(f.nameId); }

    /// @brief Every format, sorted by name hash.
    std::span<const Format> formats() const { return image->formats(); }

    /// @brief An element's children, in document order.
    std::span<const Element> children(const Element& e) const
    {
        return image->elements().subspan(e.childOff, e.childSiz);
    }

    /// @brief An element's stored attributes, sorted by key.
    std::span<const Attribute> attributes(const Element& e) const
    {
        return image->attributes().subspan(e.attrOff, e.attrSiz);
    }

    /// @brief The attribute @p key as written; null when absent or left at its default, which attrRule supplies.
    const Attribute* attribute(const Element& e, Attr key) const;

    /// @brief The text of a TEXT run or text-only element; empty when it has none.
    std::string_view text(const Element& e) const { return image->str(e.text); }

    /// @brief The text behind an interned id: a LITERAL string or an EXPR body.
    std::string_view str(uint32_t id) const { return image->str(id); }

private:
    const command::Image* image;
};
}

#endif // SHOW_FORMATS_HPP
