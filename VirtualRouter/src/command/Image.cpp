// Image.cpp

#include "Image.hpp"
#include "registry/config/ConfigFieldHash.h"

#include <stdexcept>

namespace command
{
namespace
{
template <typename T>
std::span<const T> section(const std::byte*& at, uint32_t count)
{
    std::span<const T> s(reinterpret_cast<const T*>(at), count);
    at += static_cast<size_t>(count) * sizeof(T);
    return s;
}

void fail(const char* what)
{
    throw std::runtime_error(std::string("command::Image: ") + what);
}
}

Image::Image(Storage st)
    : storage(std::move(st))
{
    if (storage.size() < sizeof(FileHeader))
        fail("buffer too small for header");

    const FileHeader* h = reinterpret_cast<const FileHeader*>(storage.data());
    if (h->magic != FileHeader::CT_MAGIC)
        fail("bad magic (not a compiled command binary)");
    if (h->version != FileHeader::CT_VERSION)
        fail("unsupported version");
    if (h->headerSize < sizeof(FileHeader) || h->headerSize % 4 != 0)
        fail("bad header size");

    // Registry ids are list positions, so another registry list would decode them as the wrong registries.
    if (h->registryHash != config::REGISTRY_FIELD_HASH_VALUE)
        fail("registry list changed since this file was written");

    const size_t total = static_cast<size_t>(h->headerSize)
                       + static_cast<size_t>(h->modeCount) * sizeof(cli::tree::ModeEntryNode)
                       + static_cast<size_t>(h->nodeCount) * sizeof(cli::tree::CommandNode)
                       + static_cast<size_t>(h->formatCount) * sizeof(show::Format)
                       + static_cast<size_t>(h->elementCount) * sizeof(show::Element)
                       + static_cast<size_t>(h->attrCount) * sizeof(show::Attribute)
                       + static_cast<size_t>(h->strCount) * sizeof(StrRef)
                       + h->blobSize;
    if (storage.size() < total)
        fail("buffer shorter than its header describes");

    const std::byte* at = storage.data() + h->headerSize;
    modeSpan    = section<cli::tree::ModeEntryNode>(at, h->modeCount);
    nodeSpan    = section<cli::tree::CommandNode>(at, h->nodeCount);
    formatSpan  = section<show::Format>(at, h->formatCount);
    elementSpan = section<show::Element>(at, h->elementCount);
    attrSpan    = section<show::Attribute>(at, h->attrCount);
    strSpan     = section<StrRef>(at, h->strCount);
    blob        = std::span<const char>(reinterpret_cast<const char*>(at), h->blobSize);

    for (const StrRef& r : strSpan)
        if (static_cast<size_t>(r.off) + r.len > blob.size())
            fail("interned string out of blob bounds");

    // Command nodes are bounds-checked as they are read; show records once here, so readers follow runs freely.
    for (const show::Element& e : elementSpan)
    {
        if (static_cast<size_t>(e.childOff) + e.childSiz > elementSpan.size())
            fail("element children out of bounds");
        if (static_cast<size_t>(e.attrOff) + e.attrSiz > attrSpan.size())
            fail("element attributes out of bounds");
        if (e.text != show::Element::STR_NONE && e.text >= strSpan.size())
            fail("element text out of bounds");
    }

    for (const show::Format& f : formatSpan)
    {
        if (f.root >= elementSpan.size())
            fail("format root out of bounds");
        if (f.nameId >= strSpan.size())
            fail("format name out of bounds");
    }

    header = h;
}

std::string_view Image::str(uint32_t id) const
{
    if (id == show::Element::STR_NONE) return {};
    if (id >= strSpan.size())
        throw std::runtime_error("command::Image: string id out of range");

    const StrRef& r = strSpan[id];
    return std::string_view(blob.data() + r.off, r.len);
}
}
