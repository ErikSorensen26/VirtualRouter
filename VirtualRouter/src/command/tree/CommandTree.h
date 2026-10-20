/**
 * @file CommandTree.h
 * @brief The CLI grammar, compiled once and mapped read-only at runtime.
 * @ingroup CLI_RUNTIME
 *
 * The grammar directory is compiled into fixed-size records in the command
 * binary (see @ref command::compile), which also carries the show formats and
 * the string table both share. This class reads only the tree's sections; the
 * show formats are read through @ref show::Formats. Normally both borrow the
 * image from the @ref command::Manager that loaded it.
 * Nothing is allocated per traversal: @c ModeEntry and @c Command are cursors
 * into the mapping, and every string is a @c string_view pointing at the blob.
 *
 * Children are laid out contiguously by the flattener, so a node locates them
 * with an offset and a count. Identical subtrees are stored once, so one record
 * can sit at several places in the tree; a cursor's node index counts the tree as
 * if nothing were shared, which keeps it unique to one path. Every accessor here bounds-checks against the
 * header's counts, because a bad index would otherwise read a valid but
 * unrelated record instead of failing.
 *
 * Lookups are keyed by @c CliMode, whose path is either a mode name or a mode
 * plus one submode. Submodes never nest deeper, which keeps the mode table flat.
 *
 * The cache is rebuilt rather than trusted whenever the build it was written by
 * no longer matches: a format change bumps the header's version, a registry
 * change shifts the ids a regId encodes, and an edit to the grammar or show
 * files changes their hash. Each is checked on open (see @ref command::load),
 * since a stale tree read as valid is a silent wrong answer rather than a
 * failure.
 *
 * Cursors borrow from the tree and must not outlive it.
 */

#ifndef COMMAND_TREE_HPP
#define COMMAND_TREE_HPP

#include <cstdint>
#include <vector>
#include <string>
#include <span>
#include <unordered_map>
#include "command/Image.hpp"
#include "nodes/Command.h"
#include "nodes/ModeEntry.h"
#include "TreePatch.h"

#include "cli/modes/Mode.hpp"

namespace utils::json { struct JsonNode; }

namespace cli::tree
{
/// @brief Interface type name to configured port count, from the hardware config.
using PortCounts = std::unordered_map<std::string, size_t>;


class CommandTree
{
public:
    CommandTree() = default;

    /// @brief Adopts a binary compiled in memory (see compiler::flattenDir); no cache, so no staleness checks.
    explicit CommandTree(std::vector<std::byte> builtBuffer);

    /// @brief Reads the tree sections of an image someone else owns, normally command::Manager; it must outlive this.
    explicit CommandTree(const command::Image& image);

    /// @brief Opens a grammar-only binary at @p binaryPath, recompiling it from @p sourcePath when stale.
    CommandTree(const std::string& sourcePath, const std::string& binaryPath);

    /// @brief Compiles the grammar directory alone and writes the binary to @p binaryPath.
    static void build(const std::string& sourcePath, const std::string& binaryPath);

    /// @brief The grammar hash recorded in the mapped file, or 0 if unbound.
    uint32_t grammarHash() const;

    /// @brief Moving keeps a borrowed image borrowed and an owned one owned.
    CommandTree(CommandTree&& other) noexcept;
    CommandTree& operator=(CommandTree&& other) noexcept;

    /**
     * @brief Reads per-interface-type port counts from a hardware config file.
     *
     * Returns an empty map when the file is missing or malformed, which leaves
     * port placeholders unresolved rather than failing session startup.
     */
    static PortCounts readPortCounts(const std::string& hwConfigPath);

    /**
     * @brief Numbers the grammar's bare "<N>" port placeholders from @p counts.
     *
     * The grammar cannot know how many ports a chassis has, so it writes a lone
     * "<N>" wherever an interface number belongs. This resolves each one against
     * the port count for the interface type it hangs off, turning "<0>" under
     * GigabitEthernet on a 10-port box into "<0-9>". Afterwards the tree reads as
     * though the range had been there all along.
     *
     * An interface type with no configured ports keeps its placeholder: matching
     * nothing is correct for a type the hardware does not have, and inventing a
     * range would accept numbers for ports that cannot exist.
     *
     * Safe to call more than once; each call recomputes from the mapping.
     */
    void applyPortCounts(const PortCounts& counts);

    /// @brief The command list for a mode; an invalid cursor when unmatched.
    ModeEntry getMode(CliMode mode) const;

    /// @brief The mode entry at a flat table index.
    ModeEntry modeEntry(size_t index) const;

    /// @brief Number of mode entries, one per command list.
    size_t modeCount() const;

    /// @brief Index of a plain mode, or NPOS when it routes to submodes.
    size_t findMode(const std::string_view modeName) const;

    /// @brief Index of a submode entry, or NPOS when absent.
    size_t findMode(const std::string_view modeName, std::string_view subName) const;

    /// @brief Returned by @ref findMode for a mode that is not in the table.
    static constexpr size_t NPOS = ~size_t{0};

private:
    friend class Command;
    friend class ModeEntry;

    /// @brief Binds the tree's sections of the image; validation is the image's.
    void bindBase();

    /**
     * @brief Text of an interned string, or empty for STR_NONE.
     *
     * Ids at or above @ref TreePatch::ID_BIAS resolve against the patch rather
     * than the mapping, which is how a renamed node reads back its new text
     * without the shared table entry -- one `<N>` serves every interface type --
     * being disturbed.
     */
    std::string_view strText(uint16_t id) const;

    /// @brief The node stored at @p idx, patched if it has an override.
    const CommandNode& nodeAt(uint32_t idx) const;

    /// @brief The cursor for a node index, or an invalid one when it names no node.
    Command locate(uint32_t virt) const;

    /// @brief The node at @p virt followed by each ancestor up to its mode's root, nearest first; empty when out of range.
    std::vector<Command> pathTo(uint32_t virt) const;

    /// @brief Length of pathTo(@p virt), without building it.
    size_t depthOf(uint32_t virt) const;

    /// @brief Walks down from the mode root that owns @p virt, calling @p visit with each cursor on the way, root first; false when out of range.
    template <class Visit>
    bool descend(uint32_t virt, Visit&& visit) const;

    /// @brief The mode entry at a flat index.
    const ModeEntryNode& modeAt(uint32_t idx) const;

    /// @brief Stored index of a parent's nth child; children are contiguous.
    uint32_t childIndex(const CommandNode& parent, uint32_t ordinal) const;

    command::Image owned;                     ///< Filled only by the constructors that load their own binary.
    const command::Image* compiled = nullptr; ///< &owned, or an image borrowed from its owner.
    TreePatch patch; ///< Runtime name overrides layered over the mapping.
    std::span<const ModeEntryNode> baseModes;
    std::span<const CommandNode> baseNodes;
    std::vector<uint32_t> modeBase; ///< Index of each mode's root; the roots' subtrees follow one another.
};
}

#endif // COMMAND_TREE_HPP
