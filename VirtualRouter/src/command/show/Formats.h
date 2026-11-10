/**
 * @file Formats.h
 * @brief Read access to the show formats compiled into the command binary.
 * @ingroup COMMAND_SHOW
 */

/**
 * @defgroup COMMAND_SHOW Compiled Show Formats
 * @ingroup COMMAND
 * @brief The show format sections of the command binary and the compiler that builds them.
 */

#ifndef SHOW_FORMATS_H
#define SHOW_FORMATS_H

#include "command/Image.h"
#include "nodes/Element.hpp"

namespace show
{
/**
 * @brief Looks compiled show formats up by name and walks their elements and attributes.
 * @ingroup COMMAND_SHOW
 *
 * A thin, copyable reader over the show sections of an Image. It holds only a pointer to the image, which must outlive
 * it, and every view it returns points into that image.
 *
 * A compiled format is a tree of Element records. An element's children and attributes are runs of consecutive
 * entries in the image's element and attribute arrays, which the Image constructor has already checked to be in range.
 * The formats are sorted by the hash of their name and each element's attributes are sorted by key, so both are found
 * by binary search.
 */
class Formats
{
public:
    /**
     * @brief Creates a reader over the show sections of an image.
     *
     * @param image The loaded binary; it must outlive this object.
     */
    explicit Formats(const command::Image& image) : image(&image) {}

    /**
     * @brief Counts the compiled formats.
     *
     * @return The number of show format files that were compiled into the binary.
     */
    size_t size() const { return image->formats().size(); }

    /**
     * @brief Finds a format by name and returns its root element.
     *
     * The name is whatever the format's <show name="..."> root declares, such as "version" — independent of the file
     * it was compiled from. The lookup hashes @p name, binary-searches the sorted formats, and then compares the real
     * name, so a different format whose hash happens to match is not returned.
     *
     * @param name The format name.
     * @return The root element of the format, valid for the life of the image. Null when no format has that name.
     */
    const Element* find(std::string_view name) const;

    /**
     * @brief Finds a format by its name's token hash and returns its root element.
     *
     * For a caller holding only the hash, such as a `hasShow()` node's showFormatHash(): the show-format table is
     * compiled after the grammar tree is flattened, so the node cannot carry the string. Without the name check
     * find(name) makes, a genuine hash collision between two format names returns the wrong one; accepted because
     * nothing downstream holds the string to re-check against.
     *
     * @param nameHash utils::tokenHash of the format name.
     * @return The root element of the format, valid for the life of the image. Null when no format has that hash.
     */
    const Element* find(uint32_t nameHash) const;

    /**
     * @brief Reads the name of a format.
     *
     * @param f A format from formats().
     * @return The name, such as "version", valid for the life of the image.
     */
    std::string_view name(const Format& f) const { return image->str(f.nameId); }

    /**
     * @brief Lists every compiled format.
     *
     * @return The format records, sorted by the hash of their name. Use find() to look one up by name.
     */
    std::span<const Format> formats() const { return image->formats(); }

    /**
     * @brief Lists the child elements of an element.
     *
     * @param e An element of a compiled format.
     * @return The children in document order, as a run of consecutive records. Empty for an element with none.
     */
    std::span<const Element> children(const Element& e) const
    {
        return image->elements().subspan(e.childOff, e.childSiz);
    }

    /**
     * @brief Lists the attributes of an element.
     *
     * @param e An element of a compiled format.
     * @return The attributes, sorted by key. Empty for an element with none.
     */
    std::span<const Attribute> attributes(const Element& e) const
    {
        return image->attributes().subspan(e.attrOff, e.attrSiz);
    }

    /**
     * @brief Finds one attribute of an element by its key.
     *
     * Binary-searches the element's attributes, which the compiler sorted by key.
     *
     * @param e   An element of a compiled format.
     * @param key The attribute to look for, such as Attr::LABEL.
     * @return The attribute, or null when the element does not carry it.
     */
    const Attribute* attribute(const Element& e, Attr key) const;

    /**
     * @brief Reads the text of an element.
     *
     * Text elements and elements whose only content is text hold their text this way.
     *
     * @param e An element of a compiled format.
     * @return The text, valid for the life of the image. Empty for an element that has none.
     */
    std::string_view text(const Element& e) const { return image->str(e.text); }

    /**
     * @brief Looks up an interned string, such as an attribute's value.
     *
     * @param id A string id taken from an element or attribute.
     * @return The text, valid for the life of the image. Empty for show::Element::STR_NONE.
     *
     * @throws std::runtime_error When @p id is out of range.
     */
    std::string_view str(uint32_t id) const { return image->str(id); }

private:
    const command::Image* image; ///< The image the views are taken from; not owned.
};
}

#endif // SHOW_FORMATS_H
