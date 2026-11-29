/**
 * @file CommandTree.h
 * @brief The CLI grammar, compiled once and mapped read-only at runtime.
 * @ingroup COMMAND_TREE
 */

/**
 * @defgroup COMMAND_TREE Command Tree
 * @ingroup COMMAND
 * @brief The compiled grammar as read at runtime: modes, command nodes, grammar keys and runtime patches.
 */

#ifndef COMMAND_TREE_HPP
#define COMMAND_TREE_HPP

#include <cstdint>
#include <vector>
#include <string>
#include <span>
#include <unordered_map>
#include "command/Image.h"
#include "nodes/Command.h"
#include "nodes/ModeEntry.h"
#include "TreePatch.h"

#include "cli/modes/Mode.hpp"

namespace utils::json { struct JsonNode; }

namespace cli::tree
{
/// @brief The configured number of ports of each interface type, keyed by the type's name as the hardware config names it.
using PortCounts = std::unordered_map<std::string, size_t>;

/**
 * @brief Read access to the grammar sections of a command binary.
 * @ingroup COMMAND_TREE
 *
 * The grammar directory is compiled into fixed-size records in the command binary (see @ref command::compile),
 * which also carries the show formats and the string table both share. This class reads only the tree's sections;
 * the show formats are read through @ref show::Formats. Normally both borrow the image from the @ref command::Manager
 * that loaded it.
 *
 * ## Architectural Role
 * Children are laid out contiguously by the flattener, so a node locates them with an offset and a count. Identical
 * subtrees are stored once, so one record can sit at several places in the tree; a cursor's node index counts the
 * tree as if nothing were shared, which keeps it unique to one path. Every accessor here bounds-checks against the
 * header's counts, because a bad index would otherwise read a valid but unrelated record instead of failing.
 *
 * Lookups are keyed by @c CliMode, whose path is either a mode name or a mode plus one submode. Submodes never nest
 * deeper, which keeps the mode table flat.
 *
 * ## Lifecycle & Ownership
 * A tree binds either an Image it owns (built or loaded by its own constructors) or one it borrows from its owner,
 * usually a command::Manager; a move keeps an owned image owned and a borrowed one borrowed, since the bound spans
 * must keep pointing at whichever image survives. Nothing is allocated per traversal: @c ModeEntry and @c Command
 * are cursors into the mapping, and every string is a @c string_view pointing at the blob, so cursors borrow from
 * the tree and must not outlive it.
 *
 * The binary this tree is built from is rebuilt rather than trusted whenever the build it was written by no longer
 * matches: a format change bumps the header's version, a registry change shifts the ids a regId encodes, and an edit
 * to the grammar or show files changes their hash. Each is checked on open (see @ref command::load), since a stale
 * tree read as valid is a silent wrong answer rather than a failure.
 */
class CommandTree
{
public:
    /// @brief An empty tree with nothing bound; every accessor other than the constructors is then undefined to call.
    CommandTree() = default;

    /**
     * @brief Adopts a binary already compiled in memory, such as by compiler::flattenDir().
     *
     * The bytes are taken as given and bound directly: there is no source path to check against, so no staleness
     * check ever rebuilds this tree.
     *
     * @param builtBuffer The bytes of a complete command binary.
     *
     * @throws std::runtime_error When the bytes do not validate as a binary (see command::Image::Image()).
     */
    explicit CommandTree(std::vector<std::byte> builtBuffer);

    /**
     * @brief Reads the tree sections of an image owned elsewhere.
     *
     * @param image The image to borrow; it must outlive this tree, including through any move.
     *
     * @throws std::runtime_error When @p image is not valid().
     */
    explicit CommandTree(const command::Image& image);

    /**
     * @brief Opens a grammar-only binary, compiling it first when it is missing or out of date.
     *
     * @param sourcePath Directory of grammar `.json` files.
     * @param binaryPath The binary to open; rewritten when it is missing or older than the sources.
     *
     * @throws std::runtime_error When the binary has to be rebuilt and a source is invalid, or when it cannot be
     *         opened even after a rebuild (see command::load()).
     */
    CommandTree(const std::string& sourcePath, const std::string& binaryPath);

    /**
     * @brief Compiles a grammar directory alone and writes the binary.
     *
     * A static convenience that does not construct a tree; use the two-argument constructor to both build and open one.
     *
     * @param sourcePath Directory of grammar `.json` files.
     * @param binaryPath The file to create or replace.
     *
     * @throws std::runtime_error When a source is invalid or the file cannot be written (see command::build()).
     */
    static void build(const std::string& sourcePath, const std::string& binaryPath);

    /**
     * @brief The grammar source hash recorded in the bound image.
     *
     * @return The hash, or 0 when the tree is unbound or its image is invalid.
     */
    uint32_t grammarHash() const;

    /**
     * @brief Takes over another tree's image, patches and mode table.
     *
     * Keeps an owned image owned and a borrowed image borrowed, since the spans a tree reads through always point
     * into whichever Image it is bound to.
     *
     * @param other The tree to take from; it is left with nothing bound.
     */
    CommandTree(CommandTree&& other) noexcept;

    /**
     * @brief Replaces this tree's image, patches and mode table with another's.
     *
     * @param other The tree to take from; it is left with nothing bound. A self-assignment does nothing.
     * @return This tree.
     */
    CommandTree& operator=(CommandTree&& other) noexcept;

    /**
     * @brief Reads per-interface-type port counts from a hardware config file.
     *
     * The file's `Interface` object is expected to map each interface type's name to an array, one entry per
     * configured port of that type; the count is the length of that array. A file that is missing, not valid JSON,
     * or shaped differently yields an empty map rather than throwing, which leaves applyPortCounts() with nothing
     * to resolve and the grammar's bare placeholders unresolved, instead of failing session startup.
     *
     * @param hwConfigPath Path to the hardware config file.
     * @return The port count of each interface type found; empty when the file could not be read as expected.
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
     *
     * @param counts The port count of each interface type, as readPortCounts() returns.
     */
    void applyPortCounts(const PortCounts& counts);

    /**
     * @brief Finds the command list for a mode.
     *
     * @param mode The mode to look up, as a prompt or a prompt plus one submode.
     * @return The mode entry.
     *
     * @throws std::runtime_error When @p mode's path is deeper than a prompt plus one submode, or names a mode not
     *         in the tree.
     */
    ModeEntry getMode(CliMode mode) const;

    /**
     * @brief The mode entry at a position in the flat mode table.
     *
     * @param index Index into the mode table, as findMode() returns.
     * @return The mode entry.
     *
     * @throws std::runtime_error When @p index is out of range.
     */
    ModeEntry modeEntry(size_t index) const;

    /**
     * @brief Counts the mode entries.
     *
     * @return The number of command lists in the tree, one per (prompt, variant) mode file that was compiled.
     */
    size_t modeCount() const;

    /**
     * @brief Finds a plain mode's entry by its prompt.
     *
     * Equivalent to findMode(modeName, {}).
     *
     * @param modeName The prompt to look for.
     * @return Its index in the mode table, or NPOS when no entry has that prompt and no submode.
     */
    size_t findMode(const std::string_view modeName) const;

    /**
     * @brief Finds a submode's entry by its prompt and submode name.
     *
     * @param modeName The prompt to look for.
     * @param subName  The submode (variant) name; empty to match a plain mode as findMode(modeName) does.
     * @return Its index in the mode table, or NPOS when no entry matches both.
     */
    size_t findMode(const std::string_view modeName, std::string_view subName) const;

    /// @brief Returned by findMode() for a mode that is not in the table.
    static constexpr size_t NPOS = ~size_t{0};

private:
    friend class Command;
    friend class ModeEntry;

    /**
     * @brief Binds the tree's sections of the compiled image and builds the per-mode root index.
     *
     * Called once by every constructor that has set @c compiled. A mode's subtree is numbered right after the
     * previous mode's, using each root's `expanded` count (the number of virtual nodes in its whole subtree,
     * accounting for shared subtrees), which is what descend() uses to find which mode a virtual index belongs to.
     *
     * @throws std::runtime_error When @c compiled is null or invalid, or a mode's root index is out of range.
     */
    void bindBase();

    /**
     * @brief Text of an interned string, or empty for STR_NONE.
     *
     * Ids at or above @ref TreePatch::ID_BIAS resolve against the patch rather
     * than the mapping, which is how a renamed node reads back its new text
     * without the shared table entry -- one `<N>` serves every interface type --
     * being disturbed.
     *
     * @param id A 16-bit string id from a command-tree record, or a patch id @c applyPortCounts() created.
     * @return The text; empty for CommandNode::STR_NONE.
     */
    std::string_view strText(uint16_t id) const;

    /**
     * @brief The node stored at a physical index, patched if applyPortCounts() has overridden it.
     *
     * @param idx Physical index into the node section.
     * @return The patched record if one exists for @p idx, otherwise the mapped one.
     *
     * @throws std::runtime_error When @p idx is out of range.
     */
    const CommandNode& nodeAt(uint32_t idx) const;

    /**
     * @brief The cursor for a virtual node index.
     *
     * @param virt A virtual index, as produced by a cursor's own indexing (see descend()).
     * @return The cursor, or an invalid one when @p virt names no node.
     */
    Command locate(uint32_t virt) const;

    /**
     * @brief The node at a virtual index followed by each of its ancestors up to its mode's root.
     *
     * @param virt A virtual index.
     * @return The chain, nearest ancestor first with @p virt's own cursor first; empty when @p virt is out of range.
     */
    std::vector<Command> pathTo(uint32_t virt) const;

    /**
     * @brief Counts pathTo(@p virt) without building it.
     *
     * @param virt A virtual index.
     * @return The depth, counting @p virt's own node; 0 when @p virt is out of range.
     */
    size_t depthOf(uint32_t virt) const;

    /**
     * @brief Walks from the root of the mode that owns a virtual index down to that index.
     *
     * A node's children are stored once per distinct subtree, so the same physical node can be reached by several
     * paths; @c virt disambiguates by counting the tree as if nothing were shared, so each virtual index names one
     * path uniquely. This walks that path, converting virtual indices to physical ones as it goes and calling
     * @p visit with each cursor from the mode root down to @p virt, in order.
     *
     * @tparam Visit A callable taking a `const Command&`.
     * @param virt  The virtual index to walk to.
     * @param visit Called with each cursor on the way, root first.
     * @return True when @p virt names a real node; false, having called @p visit zero or more times, when it does not.
     */
    template <class Visit>
    bool descend(uint32_t virt, Visit&& visit) const;

    /**
     * @brief The mode entry record at a flat index.
     *
     * @param idx Index into the mode table.
     * @return The record.
     *
     * @throws std::runtime_error When @p idx is out of range.
     */
    const ModeEntryNode& modeAt(uint32_t idx) const;

    /**
     * @brief The physical index of a parent's nth child.
     *
     * A parent's children are a contiguous run starting at its own @c subcmdOff, so this is just that offset plus
     * @p ordinal, with the bounds check that makes an out-of-range ordinal fail loudly instead of reading an
     * unrelated node.
     *
     * @param parent  The parent node.
     * @param ordinal Which child, from 0 to `parent.subcmdSiz - 1`.
     * @return The child's physical index.
     *
     * @throws std::runtime_error When @p ordinal is at or past `parent.subcmdSiz`.
     */
    uint32_t childIndex(const CommandNode& parent, uint32_t ordinal) const;

    command::Image owned;                     ///< Filled only by the constructors that load their own binary.
    const command::Image* compiled = nullptr; ///< &owned, or an image borrowed from its owner.
    TreePatch patch; ///< Runtime name overrides layered over the mapping.
    std::span<const ModeEntryNode> baseModes; ///< The mode table, bound from the compiled image.
    std::span<const CommandNode> baseNodes;   ///< The command nodes, bound from the compiled image.
    std::vector<uint32_t> modeBase; ///< Index of each mode's root; the roots' subtrees follow one another.
};
}

#endif // COMMAND_TREE_HPP
