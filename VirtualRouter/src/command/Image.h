/**
 * @file Image.h
 * @brief A compiled command binary, validated once on open and bound into a span per section.
 * @ingroup COMMAND
 */

#ifndef COMMAND_IMAGE_HPP
#define COMMAND_IMAGE_HPP

#include <cstdint>
#include <span>
#include <string_view>

#include "FileHeader.hpp"
#include "Storage.h"
#include "command/tree/nodes/Command.h"
#include "command/tree/nodes/ModeEntry.h"
#include "command/show/nodes/Element.hpp"

namespace command
{
/**
 * @brief A validated command binary, with each of its sections bound to a span.
 * @ingroup COMMAND
 *
 * The binary is a FileHeader followed by sections of fixed-size records and a character blob. The constructor checks
 * the header and that the sections lie inside the buffer, and that every reference one section makes into another
 * (a string into the blob, an element's children and attributes into their arrays, a format's root and name) is in
 * range. Readers can therefore follow show-format records without checking each step again. Command-tree records are
 * the exception: CommandTree bounds-checks those as it reads them.
 *
 * The spans point into the buffer held by the Image's Storage, not into the Image itself, so moving an Image keeps
 * them valid. The Image owns the storage, so every reader that borrows from it (CommandTree, show::Formats) must not
 * outlive it. It cannot be copied. A constructed Image never changes, so several threads may read it at once.
 *
 * @see command::load, command::Manager
 */
class Image
{
public:
    /**
     * @brief Creates an image with nothing bound.
     *
     * valid() is false, every section is empty, and str() accepts only the "no string" id.
     */
    Image() = default;

    /**
     * @brief Takes ownership of a binary, validates it, and binds its sections.
     *
     * Checks, in order: the buffer holds a whole header; the magic number and layout version match this build; the
     * header size is at least that of FileHeader and a multiple of 4; the field registry hash matches the one compiled
     * into this program; the buffer is at least as long as the header's counts describe; every string reference lies
     * inside the blob; every element's children, attributes and text, and every format's root and name, are in range.
     *
     * @param storage The bytes of the binary, either mapped from a file or held in memory; moved into the image.
     *
     * @throws std::runtime_error When any check fails. The message starts "command::Image:" and says which one,
     *         such as "bad magic", "unsupported version" or "registry list changed since this file was written".
     */
    explicit Image(Storage storage);

    Image(Image&&) noexcept = default;
    Image& operator=(Image&&) noexcept = default;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    /**
     * @brief Tells whether the image holds a binary.
     *
     * @return True for an image built from a binary; false for a default-constructed one.
     */
    bool valid() const { return header != nullptr; }

    /**
     * @brief The header of the binary.
     *
     * @return A pointer into the image's storage, valid for the life of the image. Null when valid() is false.
     */
    const FileHeader* fileHeader() const { return header; }

    /**
     * @brief The mode table.
     *
     * @return One ModeEntryNode per command list, in the order the grammar compiler wrote them.
     */
    std::span<const cli::tree::ModeEntryNode> modes() const { return modeSpan; }

    /**
     * @brief The command-tree nodes.
     *
     * Identical subtrees are stored once, so a node can be reached from several parents. A node's children are
     * contiguous, found through the node's own offset and count.
     *
     * @return Every CommandNode record. Indexes into it are the indexes the nodes use for their children.
     */
    std::span<const cli::tree::CommandNode> nodes() const { return nodeSpan; }

    /**
     * @brief The show formats.
     *
     * @return One Format per show format file, sorted by name hash so a format can be found by binary search.
     */
    std::span<const show::Format> formats() const { return formatSpan; }

    /**
     * @brief The elements of every show format.
     *
     * @return All Element records in one array. A Format names its root by index into it, and an Element names its
     *         children as a run of consecutive entries.
     */
    std::span<const show::Element> elements() const { return elementSpan; }

    /**
     * @brief The attributes of every show format element.
     *
     * @return All Attribute records in one array. An Element names its attributes as a run of consecutive entries.
     */
    std::span<const show::Attribute> attributes() const { return attrSpan; }

    /**
     * @brief Counts the interned strings.
     *
     * @return The number of strings, which is one more than the highest valid id passed to str().
     */
    size_t strCount() const { return strSpan.size(); }

    /**
     * @brief Looks up the text of an interned string.
     *
     * Show records hold 32-bit string ids, with show::Element::STR_NONE for "no string". Command-tree nodes hold
     * 16-bit ids with their own CommandNode::STR_NONE, so a tree reader tests that value first and only then
     * widens the id and calls this.
     *
     * @param id A string id from a show record or a widened tree id.
     * @return A view into the blob, valid for the life of the image. Empty for show::Element::STR_NONE.
     *
     * @throws std::runtime_error When @p id is neither STR_NONE nor smaller than strCount().
     */
    std::string_view str(uint32_t id) const;

private:
    Storage storage;                                  ///< Owns the bytes every span below points into.
    const FileHeader* header = nullptr;               ///< Start of the storage; null until the constructor has validated it.
    std::span<const cli::tree::ModeEntryNode> modeSpan;   ///< Mode table section.
    std::span<const cli::tree::CommandNode> nodeSpan;     ///< Command node section.
    std::span<const show::Format> formatSpan;         ///< Show format section.
    std::span<const show::Element> elementSpan;       ///< Show element section.
    std::span<const show::Attribute> attrSpan;        ///< Show attribute section.
    std::span<const StrRef> strSpan;                  ///< String reference section, indexed by string id.
    std::span<const char> blob;                       ///< Character blob the string references point into.
};
}

#endif // COMMAND_IMAGE_HPP
