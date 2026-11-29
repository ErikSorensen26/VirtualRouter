/**
 * @file Storage.h
 * @brief Owns the bytes of a compiled command binary.
 * @ingroup COMMAND
 */

#ifndef COMMAND_STORAGE_HPP
#define COMMAND_STORAGE_HPP

#include <vector>
#include <string>

namespace command
{
/**
 * @brief The buffer that holds a command binary, either mapped from a file or kept on the heap.
 * @ingroup COMMAND
 *
 * A binary loaded from disk is mapped read-only (MAP_PRIVATE) instead of read, so the operating system pages it in on
 * demand and the pages are shared. A binary compiled in memory is held in a vector. Callers use only data() and size(),
 * so an Image works the same on either.
 *
 * The mapping is released in the destructor, so the type is move-only: two owners would unmap the same region twice.
 * A moved-from Storage is empty. The file behind a mapping must not be truncated or rewritten in place while it is
 * mapped; build() replaces the binary by renaming a new file onto it, which leaves an existing mapping reading the old
 * contents.
 */
class Storage
{
public:
    /**
     * @brief Creates an empty storage.
     *
     * data() is null, size() is 0 and isMapped() is false.
     */
    Storage() = default;

    /**
     * @brief Takes ownership of a binary that was built in memory.
     *
     * @param v The bytes of the binary, moved in. isMapped() is false afterwards.
     */
    explicit Storage(std::vector<std::byte> v);

    /**
     * @brief Unmaps the file if the storage is mapped.
     *
     * A heap buffer is freed by its vector as usual.
     */
    ~Storage();

    /**
     * @brief Takes over another storage's buffer or mapping.
     *
     * @param o The storage to take from; it is left empty.
     */
    Storage(Storage&& o) noexcept;

    /**
     * @brief Replaces this storage's contents with another's.
     *
     * Any mapping this storage already held is released first. A self-assignment does nothing.
     *
     * @param o The storage to take from; it is left empty.
     * @return This storage.
     */
    Storage& operator=(Storage&& o) noexcept;
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;

    /**
     * @brief Maps a file read-only.
     *
     * @param path The file to map, normally the compiled command binary.
     * @return A storage whose isMapped() is true and whose size() is the size of the file.
     *
     * @throws std::runtime_error When the file cannot be opened, its size cannot be read, or it cannot be mapped,
     *         and when it is empty: a zero-length mapping is not a valid binary and would fail later at a less obvious place.
     */
    static Storage mapFile(const std::string& path);

    /**
     * @brief The first byte of the binary, whichever way it is held.
     *
     * @return A pointer into the mapping or the heap buffer, valid until this storage is destroyed, moved from or
     *         assigned to. Null for an empty storage.
     */
    const std::byte* data() const;

    /**
     * @brief The size of the binary.
     *
     * @return The size of the mapped file, or the number of bytes in the heap buffer; 0 for an empty storage.
     */
    size_t size() const { return mapped ? mappedSize : heap.size(); }

    /**
     * @brief Tells how the bytes are held.
     *
     * @return True when backed by a file mapping, false when held on the heap or empty.
     */
    bool isMapped() const { return mapped != nullptr; }

private:
    /**
     * @brief Releases the mapping if there is one.
     *
     * Leaves the storage unmapped with a mapped size of 0, so calling it again does nothing.
     */
    void unmap();

    std::vector<std::byte> heap; ///< The bytes of an in-memory binary; empty when the storage is mapped.
    void* mapped = nullptr;      ///< Start of the file mapping; null when the storage is not mapped.
    size_t mappedSize = 0;       ///< Length of the mapping in bytes; 0 when the storage is not mapped.
};
}

#endif // COMMAND_STORAGE_HPP
