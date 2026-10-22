/**
 * @file Compiler.h
 * @brief Compiles the grammar and the show formats into one packed binary, and loads it back.
 * @ingroup COMMAND
 */

#ifndef COMMAND_COMPILER_HPP
#define COMMAND_COMPILER_HPP

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "FileHeader.hpp"
#include "Image.h"

namespace command
{
/**
 * @brief Interns every string the two compilers emit, so each distinct string is stored once.
 * @ingroup COMMAND
 *
 * Ids are dense and handed out in first-seen order, which makes them stable for a given set of sources and lets the
 * binary refer to a string by a 32-bit id. The empty string is never stored: it is represented by NONE.
 * pack() then lays the stored strings out as one blob, sharing the bytes of a string that is the ending of another.
 *
 * Not thread-safe. The views returned by text() stay valid for the life of the pool.
 *
 * @warning Do not copy a pool. Its lookup table holds views into the strings of the pool that built it, so a copy
 * would look strings up through views into the original.
 */
class StringPool
{
public:
    /**
     * @brief The id that stands for "no string".
     *
     * intern() returns it for an empty string, and text() maps it back to an empty view, so an absent string and an
     * empty one are the same thing to every reader of the binary.
     */
    static constexpr uint32_t NONE = 0xFFFFFFFFu;

    /**
     * @brief Returns the id of a string, adding the string to the pool the first time it is seen.
     *
     * @param s The string to intern; it is copied, so it need not outlive the call.
     * @return The id of @p s, which is the same on every later call with equal text. NONE when @p s is empty.
     *
     * @throws std::runtime_error When the pool already holds the largest number of strings an id can name.
     */
    uint32_t intern(std::string_view s);

    /**
     * @brief Looks up the text of an id.
     *
     * @param id An id returned by intern().
     * @return A view of the string, valid until the pool is destroyed. Empty for NONE and for an id the pool never issued.
     */
    std::string_view text(uint32_t id) const;

    /**
     * @brief Counts the strings stored.
     *
     * @return The number of distinct non-empty strings interned, which is one more than the highest id issued.
     */
    size_t size() const { return strings.size(); }

    /**
     * @brief Lays the strings out as one blob and says where each one starts.
     *
     * A string that is the ending of another string (for example "ip" at the end of "show ip") is not stored again:
     * its reference points into the longer string's bytes, so two references can overlap. This is what makes the
     * binary much smaller than storing every string whole.
     *
     * @param refs Replaced with one entry per id, in id order, holding the string's offset into @p blob and its length.
     * @param blob Replaced with the bytes of the strings that are not endings of another string.
     *
     * @throws std::runtime_error When the blob would be larger than a 32-bit offset can address.
     */
    void pack(std::vector<StrRef>& refs, std::vector<char>& blob) const;

private:
    /**
     * @brief A string hash that also accepts a string_view, so the id table can be searched without building a std::string.
     *
     * Marked transparent so that std::unordered_map::find() takes a std::string_view directly.
     */
    struct Hash
    {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };

    std::deque<std::string> strings; ///< Every interned string, indexed by id. A deque, so adding one never moves the others and the views in @c ids stay valid.
    std::unordered_map<std::string_view, uint32_t, Hash, std::equal_to<>> ids; ///< Id of each string, keyed by a view into @c strings.
};

/**
 * @brief The state the grammar compiler and the show compiler share while one binary is built.
 * @ingroup COMMAND
 *
 * Both compilers intern into the same pool, which is why a string such as a keyword used in a command and in a
 * show format is stored once. One context lives for one compile() call.
 */
struct CompileContext
{
    StringPool strings; ///< The string pool both compilers intern into.

    /**
     * @brief Reports a problem that does not stop compilation.
     *
     * Writes @p msg and a newline to standard error. A problem that must stop compilation is thrown instead.
     *
     * @param msg The warning text, without a trailing newline.
     */
    void warn(std::string_view msg) const;
};

/**
 * @brief Where the two compilers read their source files from.
 * @ingroup COMMAND
 *
 * Each directory is searched recursively for files with the matching extension (GRAMMAR_EXT or SHOW_EXT).
 */
struct Sources
{
    std::string grammarDir; ///< Directory of grammar `.json` files.
    std::string showDir;    ///< Directory of show format `.xml` files. An empty name, or a directory that does not exist, compiles no formats.
};

constexpr std::string_view GRAMMAR_EXT = ".json"; ///< Extension of grammar source files, including the dot.
constexpr std::string_view SHOW_EXT = ".xml";     ///< Extension of show format source files, including the dot.

/**
 * @brief Lists the source files under a directory.
 *
 * Only regular files are listed, found recursively. The list is sorted by path, so compiling the same directory
 * always reads the files in the same order and produces the same binary.
 *
 * @param dir The directory to search.
 * @param ext The extension to match, including the dot, such as GRAMMAR_EXT.
 * @return The path of each matching file, each starting with @p dir. Empty when @p dir is empty, does not exist, or is not a directory.
 *
 * @throws std::filesystem::filesystem_error When a directory below @p dir cannot be read.
 */
std::vector<std::string> sourceFiles(const std::string& dir, std::string_view ext);

/**
 * @brief Fingerprints the source files under a directory, so a stale binary can be detected.
 *
 * Feeds XXH3-64 with each matching file's path relative to @p dir followed by its bytes, in the order sourceFiles()
 * lists them, and folds the 64-bit result to 32 bits. Renaming a file, adding one, or editing one changes the hash.
 * It is not a security hash.
 *
 * @param dir The directory to fingerprint.
 * @param ext The extension of the files to include, including the dot.
 * @return The 32-bit fingerprint, never 0 for a directory that was read. 0 when @p dir is empty or not a directory,
 *         or when any file could not be read.
 */
uint32_t hashDir(const std::string& dir, std::string_view ext);

/**
 * @brief Compiles the grammar and the show formats into the bytes of one command binary.
 *
 * Runs the grammar compiler, then the show compiler, over one shared string pool. It then checks that every `cmd`
 * path written in a show format can be typed after an action that renders that format, and finally lays the sections
 * out behind a FileHeader in the order that header documents. A format that no action renders is not checked.
 *
 * Nothing is written to disk; use build() for that.
 *
 * @param sources The directories to compile.
 * @return The complete binary, ready to write to a file or to wrap in a Storage and open as an Image.
 *
 * @throws std::runtime_error When a grammar or show source is invalid, a `cmd` path in a show format cannot be typed
 *         after any action that renders it, or a section has more entries than a 32-bit count can hold.
 */
std::vector<std::byte> compile(const Sources& sources);

/**
 * @brief Compiles the sources and writes the binary to a file.
 *
 * The bytes are written to a temporary file next to @p binaryPath (named @p binaryPath plus ".tmp") and then renamed
 * onto it. A reader that opens @p binaryPath therefore sees either the old binary or the new one, never a partly
 * written file. If compilation fails, @p binaryPath is not touched.
 *
 * @param sources    The directories to compile.
 * @param binaryPath The file to create or replace.
 *
 * @throws std::runtime_error When compilation fails, the temporary file cannot be opened or fully written, or the
 *         rename fails. After a failed rename the temporary file is removed; after a short write it is left behind.
 */
void build(const Sources& sources, const std::string& binaryPath);

/**
 * @brief Opens the command binary, rebuilding it first when it is missing or out of date.
 *
 * The binary is trusted when its recorded grammar and show hashes equal the hashes of the sources now on disk. It is
 * rebuilt with build() when it is missing, empty, truncated, written by another build (a different layout version
 * or field registry), or when a hash differs. If the grammar sources cannot be read at all there is nothing to
 * rebuild from, so an existing binary is used as it is.
 *
 * @param sources    The directories the binary is compiled from.
 * @param binaryPath The file to open, and to rebuild into when it is out of date.
 * @return The mapped image, validated by Image's constructor.
 *
 * @throws std::runtime_error When a rebuild fails, or the binary cannot be opened even after one.
 */
Image load(const Sources& sources, const std::string& binaryPath);
}

#endif // COMMAND_COMPILER_HPP
