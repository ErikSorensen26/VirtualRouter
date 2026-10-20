/**
 * TODO add doxy comment
 */

#ifndef SHOW_FORMATS_H
#define SHOW_FORMATS_H

#include "command/Image.hpp"
#include "nodes/Element.hpp"

namespace show
{
class Formats
{
public:
    explicit Formats(const command::Image& image) : image(&image) {}

    size_t size() const { return image->formats().size(); }

    const Element* find(std::string_view name) const;

    std::string_view name(const Format& f) const { return image->str(f.nameId); }

    std::span<const Format> formats() const { return image->formats(); }

    std::span<const Element> children(const Element& e) const
    {
        return image->elements().subspan(e.childOff, e.childSiz);
    }

    std::span<const Attribute> attributes(const Element& e) const
    {
        return image->attributes().subspan(e.attrOff, e.attrSiz);
    }

    const Attribute* attribute(const Element& e, Attr key) const;

    std::string_view text(const Element& e) const { return image->str(e.text); }

    std::string_view str(uint32_t id) const { return image->str(id); }

private:
    const command::Image* image;
};
}

#endif // SHOW_FORMATS_H
