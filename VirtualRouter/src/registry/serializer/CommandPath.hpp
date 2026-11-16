/**
 * @file CommandPath.hpp
 * @brief Maps a config field back to the canonical keyword path that writes it.
 * @ingroup CONFIG_SERIALIZER
 */

#ifndef CONFIG_SERIALIZER_COMMAND_PATH_HPP
#define CONFIG_SERIALIZER_COMMAND_PATH_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "cli/session/Token.hpp"
#include "command/tree/CommandTree.h"
#include "command/tree/nodes/Command.h"
#include "command/tree/nodes/ModeEntry.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/ConfigFieldResolver.hpp"
#include "registry/config/ConfigTypes.hpp"

namespace config::serializer
{
/// @brief "Not applicable" in either member slot of a @ref CommandKey.
inline constexpr uint16_t NO_MEMBER = cli::tree::CommandNode::REGISTRY_EXT_NONE;

/**
 * @brief Identifies what a @c CommandNode binds, at the granularity serialization needs.
 *
 * @c regId alone is enough for a plain value field. A tuple member (an OSPF
 * area range's `cost`) additionally needs which member, and an enum-valued
 * field additionally needs which member is being named -- two different
 * command nodes both bind AREA_TYPE, one per @c AreaType member, and each has
 * to resolve to its own node rather than to whichever the index saw first.
 *
 * @ref NO_MEMBER in either slot means "not applicable", matching
 * @c CommandNode::REGISTRY_EXT_NONE, so a plain field's key does not collide
 * with a tuple or enum field that happens to share regId's low bits.
 */
struct CommandKey
{
    uint32_t regId = ~0u;
    uint16_t tupleMember = NO_MEMBER; ///< NO_MEMBER when not a tuple member.
    uint16_t enumMember  = NO_MEMBER; ///< NO_MEMBER when not an enum-change node.

    bool operator==(const CommandKey&) const = default;
};

struct CommandKeyHash
{
    size_t operator()(const CommandKey& k) const noexcept
    {
        size_t h = std::hash<uint32_t>{}(k.regId);
        h = h * 0x100000001B3ull ^ std::hash<uint16_t>{}(k.tupleMember);
        h = h * 0x100000001B3ull ^ std::hash<uint16_t>{}(k.enumMember);
        return h;
    }
};

/**
 * @brief The reconstructed words for one command, from a mode's root to the leaf.
 *
 * Plain keywords and the fixed words of a two-token value ("cost", the enum
 * member name) all live in @c words. A field that still needs a value token
 * appended -- most scalar fields -- leaves that to the caller, since the index
 * has no value to print; only the node it found does.
 */
struct CommandWords
{
    std::vector<std::string_view> words;
    cli::tree::Command node; ///< The resolved node itself, for callers that need its flags.

    /**
     * @brief A deferred ancestor's own resolved clause ("vrf WORDVAL"), found
     * while building @c words but not yet appended to it.
     *
     * @c words never has anywhere to put this itself: the deferred word it
     * belongs after ("ospf") is already in @c words, but whatever value the
     * caller is about to append after @c words (a process id, an enum
     * member, ...) still has to come before it in the finished line --
     * "router ospf 1 vrf WORDVAL", not "router ospf vrf WORDVAL 1". Left for
     * the caller to append once its own value is in place, exactly the way
     * @c words itself already leaves a scalar field's own value to the
     * caller. Empty when nothing deferred was found on the climb, or no
     * matching entry was supplied in @c gathered.
     */
    std::vector<std::string_view> deferredClause;

    /**
     * @brief Where in @c words a deferred ancestor's own value belongs, or
     * @c words.size() when the resolved node is the value-bearing one itself
     * (the ordinary case: append at the end).
     *
     * A deferred word ahead of its resolver on the line ("filter-list prefix
     * WORD" deferred, "in"/"out" its resolver, sitting deeper in the tree)
     * sits as an *ancestor* of the node this path was actually built from,
     * not at the leaf -- unlike an ordinary placeholder, which is always the
     * resolved node itself and so always belongs last. The caller splices its
     * own value in at this index instead of appending it, and appends
     * normally when this equals words.size().
     */
    size_t deferredValueAt = 0;
};

/**
 * @brief One deferred key's already-known resolver words, supplied by the caller so @ref CommandPathIndex::buildWords
 * can append them once the climb reaching the deferred word finishes.
 *
 * A resolver ("vrf WORDVAL") is a descendant of the process key ("router ospf 1 vrf WORDVAL"), never an ancestor of
 * the deferred word, so a climb over the node's own ancestors cannot reach it. The caller (ConfigSerializer) knows the
 * resolver's value from the map key it iterates; @c words carries the resolver's literal ancestor words ("vrf") so the
 * clause reads as a complete command. See ConfigSerializer::gatheredKeys.
 */
struct GatheredKey
{
    uint16_t deferKey;
    std::vector<std::string_view> words;
};

/**
 * @brief Reverse index from a config field to the node that names it canonically.
 * @ingroup CONFIG_SERIALIZER
 *
 * Execution goes tree to field; serialization needs the other direction, which the tree does not answer alone since
 * several nodes can bind the same regId (aliases, `no` forms, a value form and an enum form). A key is a config
 * field, optionally qualified by the tuple or enum member it names (see @ref CommandKey).
 *
 * Built once from a @ref cli::tree::CommandTree and immutable after @ref build returns; borrowed cursors stay valid as
 * long as the tree does.
 *
 * ## Tie-break
 * Enum-change nodes are all kept, one per member. For other duplicates the first node the walk meets wins: modes in
 * table order, a mode's commands depth-first in child order. That is deterministic but arbitrary, so a grammar wanting
 * a specific spelling preferred should list it first under its mode.
 */
class CommandPathIndex
{
public:
    CommandPathIndex() = default;

    /// @brief Walks every mode in @p tree and indexes every config-bearing node.
    explicit CommandPathIndex(const cli::tree::CommandTree& tree)
    {
        build(tree);
    }

    /// @brief (Re)indexes from @p tree, discarding whatever this index held before.
    void build(const cli::tree::CommandTree& tree)
    {
        table.clear();
        modedRegistries.clear();
        sourceTree = &tree;
        for (size_t m = 0; m < tree.modeCount(); ++m)
        {
            cli::tree::ModeEntry mode = tree.modeEntry(m);
            if (mode.hasRegistry())
                modedRegistries.insert(mode.registryId());

            cli::tree::Command root = mode.commands();
            walk(root, 0);
        }
    }

    /// @brief The canonical path for a plain (non-tuple, non-enum) field, or empty words with an invalid node.
    CommandWords lookup(uint32_t regId, std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, NO_MEMBER, NO_MEMBER}, gathered);
    }

    /// @brief The canonical path for one member of a tuple-valued field.
    CommandWords lookupTupleMember(uint32_t regId, uint16_t member,
                                    std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, member, NO_MEMBER}, gathered);
    }

    /// @brief The canonical path for one member of an enum-valued field.
    CommandWords lookupEnumMember(uint32_t regId, uint16_t member,
                                   std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, NO_MEMBER, member}, gathered);
    }

    /**
     * @brief The path for the exact node that wrote a field, when that provenance is known.
     *
     * Sibling nodes can bind one field (a plain and a dotted-decimal spelling of a route tag, a value and a `no` form of
     * a bool), and @ref lookup resolves to whichever the build walk met first. A live field remembers which node's
     * `set()` wrote it (@c commandIndex), which is the more accurate answer when available.
     *
     * @param nodeIndex A field's recorded commandIndex; @c NO_COMMAND_INDEX (never written by a session) returns empty words.
     * @param gathered  Deferred keys already resolved on the way down, spliced in while the climb passes their word (see GatheredKey).
     * @return The words that set the field, or empty if unresolvable.
     */
    CommandWords lookupByNode(uint32_t nodeIndex, std::span<const GatheredKey> gathered = {}) const
    {
        if (nodeIndex == config::NO_COMMAND_INDEX || !sourceTree) return {};
        return buildWords(nodeIndex, gathered);
    }

    /**
     * @brief The node a field's recorded commandIndex names, for a caller that
     * walks the path itself rather than taking buildWords's filtered words --
     * see ConfigSerializer::writeTupleLine, which needs to tell a tuple-member
     * ancestor apart from a plain keyword while it walks.
     */
    cli::tree::Command nodeAt(uint32_t nodeIndex) const
    {
        if (nodeIndex == config::NO_COMMAND_INDEX || !sourceTree) return {};
        return cli::tree::Command::rebind(sourceTree, nodeIndex);
    }

    /**
     * @brief A resolver's own literal words, from just above the resolver up to (excluding) the nearest ancestor that
     * gets its own header line elsewhere: the deferred word, or any config-bearing node in between.
     *
     * Under "router ospf 1 vrf WORD" this yields "vrf" (the placeholder "1" is skipped as in buildWords). A
     * config-bearing ancestor must stop the climb too: under BGP's "address-family ipv4 multicast vrf WORD", "ipv4" is
     * its own OPTIONAL_REGISTRY_CONTAINER header (see recurseOptionalContainer), and climbing past it would duplicate
     * words that header already contributes. Used once, when a deferred owned list's key becomes known (see
     * ConfigSerializer::serializeOwnedList).
     *
     * @param resolverNodeIndex Index of the resolver node.
     * @return The literal words in command order; empty for an invalid index.
     */
    std::vector<std::string_view> resolverWords(uint32_t resolverNodeIndex) const
    {
        std::vector<std::string_view> reversed;
        if (resolverNodeIndex == config::NO_COMMAND_INDEX || !sourceTree) return reversed;

        bool first = true;
        for (const cli::tree::Command& c : cli::tree::Command::rebind(sourceTree, resolverNodeIndex).path())
        {
            if (!first && (c.node().hasDeferred() || c.node().hasConfig() || c.node().hasTraverse())) break;
            first = false;

            std::string_view name = c.name();
            if (name.empty() || name == "<cr>") continue;
            if (cli::matchVolatilePattern(name) != cli::P_NONE) continue;
            if (interface::getInterfaceType(name) != interface::InterfaceType::UNDEFINED) continue;
            reversed.push_back(name);
        }

        return {reversed.rbegin(), reversed.rend()};
    }

    /**
     * @brief True when some mode's commands write directly into this registry.
     *
     * Distinguishes a genuine CLI sub-mode (BGP's neighbor sub-mode, OSPF's
     * own `router ospf 1` mode) from a registry only ever reached by a
     * mid-command rescope with no mode of its own (OSPF's `area <N>`: every
     * `range`/`stub`/... command is one full line typed at the `router ospf`
     * prompt, restating the area number, never a separate `(config-router-area)#`).
     * The two need different serialized shapes -- see @ref
     * config::serializer::ConfigSerializer::serializeOwnedList.
     */
    bool hasOwnMode(uint16_t registryId) const
    {
        return modedRegistries.contains(registryId);
    }

private:
    /// @brief Shared implementation of lookup(), lookupTupleMember() and lookupEnumMember(); looks @p key up in the table and builds its words.
    CommandWords lookupKey(const CommandKey& key, std::span<const GatheredKey> gathered = {}) const
    {
        auto it = table.find(key);
        if (it == table.end()) return {};
        return buildWords(it->second, gathered);
    }

    /**
     * @brief Depth-first walk indexing every node that binds a field, keyword, value, or rescope alike.
     *
     * A mode's `show` subtree is skipped: it rescopes into registries to read them, never to write, so a traversal
     * there is not how any config line is spelled -- and, being met first in table order, it would otherwise win the
     * tie-break over the config mode's own spelling (`show eigrp ipv4` for `address-family ipv4`).
     *
     * @param cmd   The node to index, with its subtree.
     * @param depth 0 for a mode's root, 1 for its top-level commands.
     */
    void walk(cli::tree::Command cmd, size_t depth)
    {
        if (depth == 1 && cmd.name() == "show") return;

        const cli::tree::CommandNode& n = cmd.node();

        if (n.hasTraverse())
        {
            table.try_emplace(CommandKey{n.regId, NO_MEMBER, NO_MEMBER}, cmd.nodeIndex());
        }
        else if (n.hasConfig())
        {
            if (n.hasAmbiguousTuple())
            {
                const uint16_t member = n.tupleMember();
                const uint32_t nodeIndex = cmd.nodeIndex();
                config::forEachTupleField(config::RegistryEntries{}, n.ambiguousSchemaHash(),
                    [&](uint16_t registry, uint16_t field)
                    {
                        const uint32_t regId = cli::tree::CommandNode::packConfig(registry, field);
                        table.try_emplace(CommandKey{regId, member, NO_MEMBER}, nodeIndex);
                    });
            }
            else if (n.hasEnumChange())
                table.try_emplace(CommandKey{n.regId, NO_MEMBER, n.regExt}, cmd.nodeIndex());
            else if (n.hasTuple() && n.hasTupleEnum())
                table.try_emplace(CommandKey{n.regId, n.tupleMember(), n.tupleEnumIndex()},
                                   cmd.nodeIndex());
            else if (n.hasTuple())
                table.try_emplace(CommandKey{n.regId, n.tupleMember(), NO_MEMBER}, cmd.nodeIndex());
            else
                table.try_emplace(CommandKey{n.regId, NO_MEMBER, NO_MEMBER}, cmd.nodeIndex());
        }

        for (cli::tree::Command child : cmd)
            walk(child, depth + 1);
    }

    /**
     * @brief Walks a resolved node back to its mode's root, then reverses the collected names.
     *
     * A placeholder ancestor (`A.B.C.D`, `<0-16777215>`) contributes no word: its name is the pattern, not command text,
     * and the caller's formatValue(accessor.load()) supplies the value. The same skip covers an interface-type keyword
     * ("GigabitEthernet"), because formatValue(InterfaceKey) already reconstructs both tokens (ValueFormat.hpp) and
     * keeping the keyword would print it twice.
     *
     * @param nodeIndex Index of the resolved node.
     * @param gathered  Deferred keys already resolved on the way down, spliced in as the climb passes their word.
     * @return The words in command order, with the node they were built from.
     */
    CommandWords buildWords(uint32_t nodeIndex, std::span<const GatheredKey> gathered = {}) const
    {
        CommandWords out;
        out.node = cli::tree::Command::rebind(sourceTree, nodeIndex);

        std::vector<std::string_view> reversed;
        uint16_t deferredKeyFound = cli::tree::CommandNode::REGISTRY_EXT_NONE;
        size_t deferredValueAtFromLeaf = std::string_view::npos;
        for (const cli::tree::Command& c : out.node.path())
        {
            std::string_view name = c.name();
            const bool isPlaceholder = cli::matchVolatilePattern(name) != cli::P_NONE;

            if (!name.empty() && name != "<cr>" && c.node().hasDeferred())
            {
                deferredKeyFound = c.node().deferKey();
                if (isPlaceholder && deferredValueAtFromLeaf == std::string_view::npos)
                    deferredValueAtFromLeaf = reversed.size();
            }

            if (name.empty() || name == "<cr>") continue;
            if (isPlaceholder) continue;
            if (interface::getInterfaceType(name) != interface::InterfaceType::UNDEFINED) continue;
            reversed.push_back(name);
        }

        out.words.assign(reversed.rbegin(), reversed.rend());
        out.deferredValueAt = deferredValueAtFromLeaf == std::string_view::npos
            ? out.words.size() : out.words.size() - deferredValueAtFromLeaf;

        if (deferredKeyFound != cli::tree::CommandNode::REGISTRY_EXT_NONE)
        {
            for (const GatheredKey& g : gathered)
            {
                if (g.deferKey != deferredKeyFound) continue;
                out.deferredClause = g.words;
                break;
            }
        }

        return out;
    }

    const cli::tree::CommandTree* sourceTree = nullptr;
    std::unordered_map<CommandKey, uint32_t, CommandKeyHash> table;
    std::unordered_set<uint16_t> modedRegistries;
};
}

#endif // CONFIG_SERIALIZER_COMMAND_PATH_HPP
