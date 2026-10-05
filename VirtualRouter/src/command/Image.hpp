// Image.hpp: a compiled command binary, validated once on open and bound into a span per section.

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
class Image
{
public:
    Image() = default;

    /// @brief Validates @p storage (magic, version, registry list, every section and reference in bounds) and binds its sections.
    explicit Image(Storage storage);

    Image(Image&&) noexcept = default;
    Image& operator=(Image&&) noexcept = default;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    /// @brief False for a default-constructed image, which binds nothing.
    bool valid() const { return header != nullptr; }

    /// @brief The header; null for an invalid image.
    const FileHeader* fileHeader() const { return header; }

    std::span<const cli::tree::ModeEntryNode> modes() const { return modeSpan; }
    std::span<const cli::tree::CommandNode> nodes() const { return nodeSpan; }
    std::span<const show::Format> formats() const { return formatSpan; }
    std::span<const show::Element> elements() const { return elementSpan; }
    std::span<const show::Attribute> attributes() const { return attrSpan; }

    /// @brief Number of interned strings.
    size_t strCount() const { return strSpan.size(); }

    /// @brief The text of an interned string; empty for show::Element::STR_NONE (tree readers test their 16-bit STR_NONE first).
    std::string_view str(uint32_t id) const;

private:
    Storage storage;
    const FileHeader* header = nullptr;
    std::span<const cli::tree::ModeEntryNode> modeSpan;
    std::span<const cli::tree::CommandNode> nodeSpan;
    std::span<const show::Format> formatSpan;
    std::span<const show::Element> elementSpan;
    std::span<const show::Attribute> attrSpan;
    std::span<const StrRef> strSpan;
    std::span<const char> blob;
};
}

#endif // COMMAND_IMAGE_HPP
