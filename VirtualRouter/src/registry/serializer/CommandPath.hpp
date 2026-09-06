/**
 * @file CommandPath.hpp
 * @brief Maps a config field back to the canonical keyword path that writes it.
 * @ingroup CONFIG_SERIALIZER
 *
 * Execution goes tree -> field: a matched @c CommandNode carries a regId and
 * writes whatever it names. Serialization needs the other direction -- a field
 * the caller already has, and the words that would set it -- which is not a
 * question the grammar tree answers on its own, since several nodes can bind
 * the same regId (aliases, `no` forms, a value form and an enum form).
 *
 * @c CommandPathIndex resolves that ambiguity once, at load time, rather than
 * on every field printed: it walks every mode's command list and keeps the
 * first node it meets for each key, so the same field always serializes to the
 * same words regardless of which phrasing a session actually used to set it.
 * "First seen" is a deliberate, cheap tie-break -- see the class doc below --
 * not a claim that it is the best of the candidates.
 *
 * A key is a config field, optionally qualified by which tuple member or enum
 * member it names; see @ref CommandKey.
 */

#ifndef CONFIG_SERIALIZER_COMMAND_PATH_HPP
#define CONFIG_SERIALIZER_COMMAND_PATH_HPP

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "cli/session/Token.hpp"
#include "cli/tree/CommandTree.h"
#include "cli/tree/nodes/Command.h"
#include "cli/tree/nodes/ModeEntry.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/ConfigFieldResolver.hpp"
#include "registry/config/ConfigTypes.hpp"

namespace config::serializer
{
/**
 * @brief Identifies what a @c CommandNode binds, at the granularity serialization needs.
 *
 * @c regId alone is enough for a plain value field. A tuple member (an OSPF
 * area range's `cost`) additionally needs which member, and an enum-valued
 * field additionally needs which member is being named -- two different
 * command nodes both bind AREA_TYPE, one per @c AreaType member, and each has
 * to resolve to its own node rather than to whichever the index saw first.
 *
 * @c CONFIG_EXT_NONE in either slot means "not applicable", matching
 * @c CommandNode::CONFIG_EXT_NONE, so a plain field's key does not collide
 * with a tuple or enum field that happens to share regId's low bits.
 */
struct CommandKey
{
    uint32_t regId = ~0u;
    uint16_t tupleMember = 0xFFFFu; ///< CommandNode::CONFIG_EXT_NONE when not a tuple member.
    uint16_t enumMember  = 0xFFFFu; ///< CommandNode::CONFIG_EXT_NONE when not an enum-change node.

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
 * @brief One deferred key's already-known resolver words, supplied by the
 * caller so @ref CommandPathIndex::buildWords can append them once the climb
 * that reaches the deferred word finishes.
 *
 * A resolver ("vrf WORDVAL") is a *descendant* of the process key that itself
 * sits between the resolver and the deferred word ("router ospf 1 vrf
 * WORDVAL": WORD's ancestors are vrf, then 1, then ospf) -- never an ancestor
 * of the deferred word itself, so a climb that only ever visits out.node's
 * own ancestors can never reach it by climbing alone. The caller
 * (ConfigSerializer) already knows the resolver's value the moment it
 * iterates a deferred owned list (the map key it is iterating over); @c words
 * additionally carries the resolver's own literal ancestor words ("vrf") that
 * lie strictly between it and the deferred word, so the appended clause reads
 * as a complete command ("vrf WORDVAL"), not a bare value. See
 * ConfigSerializer::gatheredKeys.
 */
struct GatheredKey
{
    uint16_t deferKey;
    std::vector<std::string_view> words;
};

/**
 * @brief Reverse index from a config field to the node that names it canonically.
 *
 * Built once from a @ref cli::tree::CommandTree and kept for the process
 * lifetime; nothing here mutates after @ref build returns. Cursors borrowed
 * from the tree stay valid exactly as long as the tree does, same as every
 * other @c Command in this codebase.
 *
 * ## Tie-break
 * Several nodes can bind one field -- a value form and a `no` form toggling
 * the same bool, or one enum-change node per member of an enum-valued field.
 * The enum case needs every member kept, since each is a different value; the
 * others are genuine duplicates of one one field; the first one the walk
 * meets wins and the rest are ignored. Modes are walked in table order and a
 * mode's commands depth-first in child order, so "first" is deterministic
 * across builds of the same grammar, but is a stable choice rather than a
 * best one -- a grammar wanting a *specific* spelling preferred should list
 * it first under its mode rather than rely on this.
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
            walk(root);
        }
    }

    /// @brief The canonical path for a plain (non-tuple, non-enum) field, or empty words with an invalid node.
    CommandWords lookup(uint32_t regId, std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, 0xFFFFu, 0xFFFFu}, gathered);
    }

    /// @brief The canonical path for one member of a tuple-valued field.
    CommandWords lookupTupleMember(uint32_t regId, uint16_t member,
                                    std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, member, 0xFFFFu}, gathered);
    }

    /// @brief The canonical path for one member of a tuple-valued field that is itself an enum,
    /// naming the specific enum member -- the tuple counterpart of lookupEnumMember.
    CommandWords lookupTupleEnumMember(uint32_t regId, uint16_t member, uint16_t enumMember,
                                        std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, member, enumMember}, gathered);
    }

    /// @brief The canonical path for one member of an enum-valued field.
    CommandWords lookupEnumMember(uint32_t regId, uint16_t member,
                                   std::span<const GatheredKey> gathered = {}) const
    {
        return lookupKey(CommandKey{regId, 0xFFFFu, member}, gathered);
    }

    /**
     * @brief The path for the exact node that wrote a field, when that provenance is known.
     *
     * Several sibling nodes can bind one field -- a plain-numeric and a
     * dotted-decimal spelling of the same route tag, a value form and a `no`
     * form of the same bool. @ref lookup and friends always resolve to
     * whichever of those the index's one-time build walk met first, a stable
     * but arbitrary tie-break (see the class doc). A live field remembers
     * which node's `set()` actually wrote it (@c commandIndex, threaded
     * through the accessor of the same name) -- when that is available, its
     * own path is the more accurate answer and should be preferred over the
     * tie-break.
     *
     * @param nodeIndex  A field's recorded commandIndex. @c NO_COMMAND_INDEX
     *                    (never written by a session) returns empty words,
     *                    same as an unresolvable key would from @ref lookup.
     * @param gathered   Deferred keys already resolved on the way down to
     *                    this field, so a deferred ancestor's own words can
     *                    be spliced in while the climb passes through it --
     *                    see GatheredKey's doc. Empty for a caller with none
     *                    on hand, same as omitting it.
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
     * @brief A resolver's own literal words, from just above the resolver
     * itself up to (but excluding) the nearest ancestor that already gets
     * its own header line elsewhere -- the deferred word itself, or any
     * config-bearing node in between.
     *
     * `WORD`'s ancestors under "router ospf 1 vrf WORD" are "vrf", then "1",
     * then "ospf" (the deferred word) -- stopping there leaves "vrf", the
     * resolver's own literal path, with "1" (a placeholder, not a literal
     * ancestor) filtered out the same way buildWords already skips one.
     *
     * BGP's own "address-family ipv4 multicast vrf WORD" is why a config-
     * bearing ancestor also has to stop the climb, not just a deferred one:
     * WORD's ancestors are "vrf", "multicast", "ipv4" (config:
     * BgpAfVrf::IPV4_UNICAST, its own OPTIONAL_REGISTRY_CONTAINER header
     * elsewhere in this same recursion -- see recurseOptionalContainer),
     * then "address-family" (the deferred word). Climbing past "ipv4" would
     * duplicate words its own header already contributes ("address-family
     * ipv4 ipv4 multicast vrf WORD" instead of "... ipv4 multicast vrf
     * WORD"); stopping there instead leaves exactly "multicast", "vrf" --
     * only what is unique to this resolver's own path.
     *
     * Used once, at the point a deferred owned list's own key becomes known
     * (see ConfigSerializer::serializeOwnedList), not per field the way
     * lookupByNode/buildWords are.
     */
    std::vector<std::string_view> resolverWords(uint32_t resolverNodeIndex) const
    {
        std::vector<std::string_view> reversed;
        if (resolverNodeIndex == config::NO_COMMAND_INDEX || !sourceTree) return reversed;

        bool first = true;
        for (cli::tree::Command c = cli::tree::Command::rebind(sourceTree, resolverNodeIndex);
             c; c = c.parent())
        {
            if (!first && (c.node().hasDeferred() || c.node().hasConfig())) break;
            first = false;

            std::string_view name = c.name();
            if (name.empty() || name == "<cr>") continue;
            if (cli::matchVolatilePattern(name) != cli::P_NONE) continue;
            if (interface::getInterfaceType(name) != interface::InterfaceType::UNDEFINED) continue;
            reversed.push_back(name);
        }

        std::vector<std::string_view> out(reversed.rbegin(), reversed.rend());
        return out;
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
    CommandWords lookupKey(const CommandKey& key, std::span<const GatheredKey> gathered = {}) const
    {
        auto it = table.find(key);
        if (it == table.end()) return {};
        return buildWords(it->second, gathered);
    }

    /// @brief Depth-first walk indexing every node that binds a field, keyword or value alike.
    void walk(cli::tree::Command cmd)
    {
        const cli::tree::CommandNode& n = cmd.node();

        if (n.hasConfig())
        {
            if (n.hasAmbiguousTuple())
            {
                // Names its schema, not a field -- index it under every
                // concrete field that schema is actually stored in, since
                // execution decides which one applies per line, not the
                // grammar. See CommandNode::hasAmbiguousTuple().
                const uint16_t member = n.tupleMember();
                const uint32_t nodeIndex = cmd.nodeIndex();
                config::forEachTupleField(config::RegistryEntries{}, n.ambiguousSchemaHash(),
                    [&](uint16_t registry, uint16_t field)
                    {
                        const uint32_t regId = cli::tree::CommandNode::packConfig(registry, field);
                        table.try_emplace(CommandKey{regId, member, 0xFFFFu}, nodeIndex);
                    });
            }
            else if (n.hasEnumChange())
                table.try_emplace(CommandKey{n.regId, 0xFFFFu, n.regExt}, cmd.nodeIndex());
            else if (n.hasTuple() && n.hasTupleEnum())
                table.try_emplace(CommandKey{n.regId, n.tupleMember(), n.tupleEnumIndex()},
                                   cmd.nodeIndex());
            else if (n.hasTuple())
                table.try_emplace(CommandKey{n.regId, n.tupleMember(), 0xFFFFu}, cmd.nodeIndex());
            else
                table.try_emplace(CommandKey{n.regId, 0xFFFFu, 0xFFFFu}, cmd.nodeIndex());
        }

        for (cli::tree::Command child : cmd)
            walk(child);
    }

    /**
     * @brief Walks a resolved node back to its mode's root, then reverses the collected names.
     *
     * A placeholder ancestor (`A.B.C.D`, `<0-16777215>`, ...) contributes no
     * word of its own -- its *name* is the pattern it matches against, not
     * literal command text, so printing it verbatim would spell "range
     * A.B.C.D 100" instead of "range 10.0.0.0 100". Its value is what the
     * caller's formatValue(accessor.load()) supplies instead. The genuine
     * two-token case (an address and a mask, both placeholders, both fixed
     * grammar positions) still resolves correctly this way: both ends are
     * skipped here and the caller is responsible for both values, same as it
     * already is for a lone placeholder.
     *
     * An interface-type ancestor ("GigabitEthernet", "Loopback", ...) is
     * skipped the same way, though it is a literal keyword rather than a
     * placeholder pattern: the grammar spells an interface as that keyword
     * plus a number (see Variables.json's "interface" definition), but
     * @c formatValue(InterfaceKey) already reconstructs both tokens on its
     * own (ValueFormat.hpp). Keeping the keyword here as well as in the
     * value would print it twice -- "passive-interface GigabitEthernet
     * GigabitEthernet 0" instead of "passive-interface GigabitEthernet 0".
     */
    CommandWords buildWords(uint32_t nodeIndex, std::span<const GatheredKey> gathered = {}) const
    {
        CommandWords out;
        out.node = cli::tree::Command::rebind(sourceTree, nodeIndex);

        std::vector<std::string_view> reversed;
        uint16_t deferredKeyFound = cli::tree::CommandNode::REGISTRY_EXT_NONE;
        // Position, counted from the leaf end (i.e. an index into
        // `reversed`), of a deferred ancestor found along the way that is
        // ALSO its own value-bearing placeholder -- converted to a forward
        // index once the walk reverses into out.words. npos means none was
        // found: the ordinary case, a value belongs at the very end.
        size_t deferredValueAtFromLeaf = std::string_view::npos;
        for (cli::tree::Command c = out.node; c; c = c.parent())
        {
            std::string_view name = c.name();
            const bool isPlaceholder = cli::matchVolatilePattern(name) != cli::P_NONE;

            // A deferred ancestor typically has no value of its own to place
            // -- "ospf" in "router ospf 1 vrf WORDVAL" is a literal keyword,
            // and what it is missing (the resolver's own clause) is handled
            // below via deferredClause instead, appended once the whole
            // climb finishes (the resolver always types after the deferred
            // word's own header is complete, never spliced into the middle
            // of it). A deferred ancestor that is *also* a placeholder --
            // "WORD" in "filter-list prefix WORD in", deferred and the very
            // value the resolver ("in") eventually names -- is different:
            // out.node here already IS the resolver, so this climb is the
            // one place that ever sees where WORD's own value belongs, and
            // only the first (deepest) one matters, since two such ancestors
            // on one path is not a shape this grammar uses.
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

        // Left in deferredClause rather than appended to words directly --
        // out.node's own value (a process id, an enum member, ...) still has
        // to land between them once the caller appends it, and this function
        // has no way to know when that append will happen. See
        // CommandWords::deferredClause's doc.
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
