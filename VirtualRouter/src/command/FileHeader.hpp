/**
 * @file FileHeader.hpp
 * @brief On-disk header of the command binary.
 * @ingroup COMMAND
 */

#ifndef COMMAND_FILE_HEADER_HPP
#define COMMAND_FILE_HEADER_HPP

#include <cstdint>

namespace command
{
/**
 * @brief Where one interned string lives in the blob.
 * @ingroup COMMAND
 *
 * The blob is not a list of separate strings: a string that is the ending of a longer one points into the longer
 * string's bytes (see StringPool::pack()), so two references may overlap and the same bytes may be named by several
 * ids. The record is part of the on-disk format; changing its size or fields needs a FileHeader::CT_VERSION bump.
 */
struct StrRef
{
    uint32_t off = 0; ///< Byte offset of the first character from the start of the blob.
    uint32_t len = 0; ///< Length in bytes. The characters are not null-terminated.
};

static_assert(sizeof(StrRef) == 8, "StrRef layout is the on-disk format");

/**
 * @brief The fixed record at the start of a command binary.
 * @ingroup COMMAND
 *
 * Sections follow back to back in this order:
 * [FileHeader][ModeEntryNode[]][CommandNode[]][show::Format[]][show::Element[]][show::Attribute[]][StrRef[]][char blob]
 *
 * Holds the entry count of every section that follows, so a reader can find each one, and the three values that decide
 * whether a binary left on disk can still be trusted: the layout version, a hash of the config field registry, and
 * a hash of each set of source files. Image checks the magic, version, header size, registry hash and counts before
 * it binds any section; load() compares the two source hashes with the sources to decide whether to rebuild.
 *
 * The struct is written to the file as raw bytes, so its layout is the file format. Adding, removing or reordering a
 * field, or changing a section's record type, must bump CT_VERSION.
 */
struct FileHeader
{
    static constexpr uint32_t CT_MAGIC = 0x5844494Au; ///< The bytes "JIDX" when the file is read on a little-endian machine; marks the file as a command binary.

    /**
     * @brief Version of the on-disk layout.
     *
     * Image refuses a file with a different version. Raise it on any layout change, or an old binary left on disk would
     * be read as valid and decoded wrongly.
     */
    static constexpr uint16_t CT_VERSION = 11;

    uint32_t magic         = CT_MAGIC;
    uint16_t version       = CT_VERSION;
    uint16_t headerSize    = sizeof(FileHeader); ///< Size of this header in bytes as written; the first section starts this far into the file. Image rejects a value smaller than sizeof(FileHeader) or not a multiple of 4.

    uint32_t modeCount     = 0; ///< Number of ModeEntryNode records: one per command list.
    uint32_t nodeCount     = 0; ///< Number of CommandNode records; identical subtrees are stored once.

    uint32_t formatCount   = 0; ///< Number of show::Format records: one per non-empty show format file, named by its file stem.
    uint32_t elementCount  = 0; ///< Number of show::Element records across all formats.
    uint32_t attrCount     = 0; ///< Number of show::Attribute records across all formats.

    uint32_t strCount      = 0; ///< Number of StrRef records, one per interned string; shared by the tree and the show formats.
    uint32_t blobSize      = 0; ///< Size in bytes of the character blob that the StrRef records point into.

    uint32_t registryHash  = 0; ///< config::REGISTRY_FIELD_HASH_VALUE when written. Registry ids are positions in a list, so a binary written against a different registry list would decode every id as the wrong registry; Image refuses it.
    uint32_t grammarHash   = 0; ///< hashDir() of the grammar sources when written, so an edit to them makes load() rebuild; 0 when it could not be computed.
    uint32_t showHash      = 0; ///< hashDir() of the show format sources when written, used the same way as @c grammarHash.
};

static_assert(sizeof(FileHeader) % 4 == 0, "FileHeader must keep the first section aligned");
}

#endif // COMMAND_FILE_HEADER_HPP
