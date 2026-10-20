// FileHeader.hpp: on-disk header of the command binary; sections follow back to back in this order:
// [FileHeader][ModeEntryNode[]][CommandNode[]][show::Format[]][show::Element[]][show::Attribute[]][StrRef[]][char blob]

#ifndef COMMAND_FILE_HEADER_HPP
#define COMMAND_FILE_HEADER_HPP

#include <cstdint>

namespace command
{
/// @brief One interned string's place in the blob; tail-merged strings share bytes, so offsets may overlap.
struct StrRef
{
    uint32_t off = 0;
    uint32_t len = 0;
};

static_assert(sizeof(StrRef) == 8, "StrRef layout is the on-disk format");

/// @brief Counts for every section plus the checks that decide whether a cached binary is still valid.
struct FileHeader
{
    static constexpr uint32_t CT_MAGIC = 0x5844494Au;
    static constexpr uint16_t CT_VERSION = 11; // Bump on any layout change, or a stale cache reads as valid.

    uint32_t magic         = CT_MAGIC;
    uint16_t version       = CT_VERSION;
    uint16_t headerSize    = sizeof(FileHeader);

    uint32_t modeCount     = 0; ///< Mode entries, one per command list.
    uint32_t nodeCount     = 0;

    uint32_t formatCount   = 0; ///< Show formats, one per source file.
    uint32_t elementCount  = 0;
    uint32_t attrCount     = 0;

    uint32_t strCount      = 0; ///< Interned strings, shared by every section.
    uint32_t blobSize      = 0;

    uint32_t registryHash  = 0; ///< config::REGISTRY_FIELD_HASH when written; regIds are positions, so a change misreads them.
    uint32_t grammarHash   = 0; ///< Hash of the grammar sources, so an edit rebuilds the cache; 0 when not recorded.
    uint32_t showHash      = 0; ///< Hash of the show format sources, on the same terms.
};

static_assert(sizeof(FileHeader) % 4 == 0, "FileHeader must keep the first section aligned");
}

#endif // COMMAND_FILE_HEADER_HPP
