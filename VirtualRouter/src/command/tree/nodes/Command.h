/**
 * @file Command.h
 * @brief A node in the flattened command tree, and a cursor over it.
 * @ingroup COMMAND_TREE
 */

#ifndef COMMAND_TREE_NODE_H
#define COMMAND_TREE_NODE_H

#include <cstdint>
#include <string_view>
#include <vector>

namespace cli::tree
{
/**
 * @brief Widest sibling set a per-line "already used" mask can track.
 *
 * Bounds the recursive property: it remembers which siblings a line has already
 * taken, and the mask holding that is one word wide.
 */
constexpr size_t MAX_TRACKED_SIBLINGS = 64;

class CommandTree;

/**
 * @brief The packed on-disk record for one node of the flattened command tree.
 * @ingroup COMMAND_TREE
 *
 * Holds everything about one keyword: ids into the string tables for its name and description, the span of its
 * children (an offset and a count into the shared node array, since identical subtrees are stored once), its
 * property @c flags, and the config field, action, mode or other binding those flags describe. The accessors below
 * decode that binding; most state is meaningless unless the matching `has...()` says it applies. The layout is the
 * on-disk format, so a field cannot be added, removed or resized without a FileHeader::CT_VERSION bump.
 *
 * Callers normally read a node through a Command cursor rather than directly; direct access is for code (such as
 * CommandTree itself) that already holds a validated reference.
 */
struct CommandNode
{
    enum Property : uint32_t
    {
        NEGATE              = 1u << 0,
        NEGATE_ALL          = 1u << 1,
        NEGATE_HIDE         = 1u << 2,
        NEGATE_SHOW         = 1u << 3,
        RECURSIVE           = 1u << 4, // On a parent: its children may repeat.
        MULTI_USE           = 1u << 5, // In a recursive set: this child is not spent when used.
        RECURSE             = 1u << 6, // In a recursive set: the set is re-offered at this node's <cr>, not only at the branch's last one.
        MODE_CHANGE         = 1u << 7, // Entering a mode; regExt names which one.
        TUPLE_CHANGE        = 1u << 8,
        ENUM_CHANGE         = 1u << 9,
        MODE_EXIT           = 1u << 10, // Leaving one mode, as `exit` does.
        ENUM_BITMAP         = 1u << 11, // Qualifies ENUM_CHANGE; the field is a bitmap.
        REGISTRY_CHANGE     = 1u << 12, // Binds a container: rescopes the line, reverts after.
        DEFERRED            = 1u << 13, // Holds its value under a key; regExt names which.
        RESOLVER            = 1u << 14, // Supplies the value for a key; regExt names which.
        TUPLE_ENUM          = 1u << 15, // Qualifies TUPLE_CHANGE; regExt is split, see tupleEnumIndex().
        RECURSE_EXCLUDE_ALL = 1u << 16, // In a repeat set: using this member ends the set outright.
        RECURSE_HIDE        = 1u << 17, // In a repeat set: absent from the re-offer once a sibling is used.
        RECURSE_SHOW_ALL    = 1u << 18, // In a repeat set: using this member waives RECURSE_HIDE for the rest of the line.
        RECURSE_EXCLUDE     = 1u << 19, // In a repeat set: using this member drops the named siblings in recurseExcludeId.
        ACTION              = 1u << 20, // regId names an action entry rather than a config field; see hasAction().
        SUPPORTED           = 1u << 21, // Computed by the flattener: every <cr> below this node ends on a config write.
        PARTIALLY_SUPPORTED = 1u << 22, // Computed by the flattener: some but not all <cr>s below this node end on a config write.
        MODE_CHANGE_CARRIES_SCOPE = 1u << 23, // Qualifies MODE_CHANGE: enters the mode with the caller's current scope, binding no field.
        RECURSE_INCLUDE     = 1u << 24, // Qualifies RECURSE_EXCLUDE: recurseExcludeId names the siblings to KEEP, not drop.
        TRAVERSE            = 1u << 25, // regId names a container field to rescope into; writes nothing itself. See hasTraverse().
        AMBIGUOUS_TUPLE     = 1u << 26, // Qualifies TUPLE_CHANGE: regId holds the schema's raw type hash.
        SHOW                = 1u << 27, // regExt names a show format; writes nothing itself. See hasShow().
        TRAVERSE_ALL        = 1u << 28, // On a resolver or a traversal: an unnamed show covers every entry of the list, not only the default one. See hasTraverseAll().
    };

    /**
     * @brief A tuple member that is an enum needs two numbers where every other node
     * needs one: which member of the tuple, and which member of the enum. Both
     * live in regExt, eight bits each.
     *
     * Still a cap, so both halves stay range-checked when they are packed.
     * Silently truncating a member or an enumerator would write the wrong value
     * at runtime with nothing to trace it back to, which no amount of headroom
     * makes safe.
     */
    static constexpr uint16_t TUPLE_ENUM_BITS = 8;
    static constexpr uint16_t TUPLE_ENUM_MASK = (1u << TUPLE_ENUM_BITS) - 1;
    static constexpr uint16_t TUPLE_ENUM_MAX  = TUPLE_ENUM_MASK;

    static constexpr uint16_t packTupleEnum(uint16_t member, uint16_t enumIdx)
    {
        return static_cast<uint16_t>((enumIdx << TUPLE_ENUM_BITS) | member);
    }

    /**
     * @brief RegId packs the config field this command writes into 32 bits: the
     * high 12 bits are the registry id, the low 20 bits the enum index within
     * that registry.
     *
     * REGISTRY_NONE marks a command that sets no config field, which is most of
     * them -- containers like "ip" or "router" only exist to be descended
     * through. It reserves the top registry id, so ids run 0..4094.
     */
    static constexpr uint32_t REGISTRY_FIELD_ENUM_BITS = 20;
    static constexpr uint32_t REGISTRY_FIELD_ENUM_MASK = (1u << REGISTRY_FIELD_ENUM_BITS) - 1;
    static constexpr uint32_t REGISTRY_FIELD_MAX_REGISTRY = (1u << (32 - REGISTRY_FIELD_ENUM_BITS)) - 2;

    static constexpr uint32_t REGISTRY_NONE = 0xFFFFFFFFu;
    static constexpr uint16_t REGISTRY_EXT_NONE = 0xFFFFu;

    static constexpr uint16_t STR_NONE = 0xFFFFu; ///< Id of an interned string that is absent rather than empty.

    uint32_t subcmdOff;               ///< Index of the first child node.
    uint32_t regId = REGISTRY_NONE;  ///< Packed registry id and field index.
    uint32_t flags = 0;               ///< Property bits.
    uint16_t nameId = STR_NONE;       ///< Interned name; STR_NONE when unnamed.
    uint16_t descId = STR_NONE;       ///< Interned description; STR_NONE when absent.
    uint16_t subcmdSiz = 0;           ///< Children under subcmdOff.
    uint16_t regExt = REGISTRY_EXT_NONE;
    uint16_t deferKeyId = REGISTRY_EXT_NONE;
    uint16_t recurseExcludeId = STR_NONE; ///< CSV of sibling names; dropped, or kept when RECURSE_INCLUDE qualifies it.
    uint32_t expanded = 1;            ///< Nodes in this subtree counting itself, as if no subtree were shared; numbers the tree's virtual indices.
    uint32_t reserved = 0;            ///< The show format hash of a node that both traverses and shows, where regId is the traversed field; otherwise a growth slot.

    bool has(Property o) const { return flags & o; }

    /**
     * @brief True when this command writes a config field.
     *
     * regId is shared with an action binding, a traverse binding and a show
     * binding (see hasAction(), hasTraverse(), hasShow()), so this also checks
     * all three are clear -- otherwise a `clear ip bgp` node would read as both
     * a config write and an action, and a container field would read as both a
     * write and a rescope.
     */
    bool hasConfig() const { return regId != REGISTRY_NONE && !(flags & (ACTION | TRAVERSE | SHOW)); }

    /**
     * @brief True when this command runs an action rather than writing config.
     */
    bool hasAction() const { return regId != REGISTRY_NONE && (flags & ACTION); }

    /**
     * @brief True when this command rescopes the rest of its own line into a
     * container field, rather than writing a value or running an action.
     *
     * regId packs the same (registry, field index) pair a config write does,
     * against config::RegistryEntries -- the field just has to be a container
     * type (see config::resolveScopeAt's isContainer). Unlike the old
     * REGISTRY_CHANGE, this is a kind of its own: a traverse node writes
     * nothing, so it needs no config binding of its own to ride on.
     */
    bool hasTraverse() const { return regId != REGISTRY_NONE && (flags & TRAVERSE); }

    /**
     * @brief True when this command renders a show format rather than writing
     * config, running an action, or rescoping.
     *
     * The show-format table (Format::nameHash) is built from the show/ XML
     * files in the same compile pass that builds this tree, by a separate
     * compiler (see ShowCompiler.cpp), and is itself searched by hash at
     * runtime -- unlike a config field or action, there is no compile-time
     * C++ type list to resolve a format name against while this tree is
     * being built. regId holds the raw utils::tokenHash of the format name
     * instead of a packed (registry, index) pair, the same way
     * ambiguousSchemaHash() does for a schema name link() cannot resolve yet.
     */
    bool hasShow() const { return (flags & SHOW) && regId != REGISTRY_NONE; }

    /**
     * @brief True when an unnamed show covers every entry of the list this node widens, not only the default entry.
     *
     * A show that traverses an owned list without naming an entry reads the list's default entry (the VRF `""`, say).
     * A traversal carrying this property covers every entry instead, and a resolver carrying it, such as `all`, does
     * the same for the traversal it pairs with. The flattener accepts it on either;
     * cli::execution::utils::mergeDeferredResolver copies it from a resolver onto the line, and
     * Executor::handleTraverse reads the traversal node's own flag as well.
     */
    bool hasTraverseAll() const { return flags & TRAVERSE_ALL; }

    /**
     * @brief Token hash of the show format name this command renders; only with hasShow().
     *
     * A node that only shows keeps the hash in regId. A traversal that also shows needs regId for the field it
     * rescopes into, so its hash is in reserved.
     */
    uint32_t showFormatHash() const { return (flags & TRAVERSE) ? reserved : regId; }

    /**
     * @brief True when every <cr> reachable from here ends on a config write.
     *
     * Computed once by the flattener, bottom-up. What has to hasConfig() is
     * whichever node sits immediately before the <cr>, not merely something
     * earlier on the line -- so a <cr> that is this node's own child needs
     * this node's own hasConfig(), and a <cr> reached through a further
     * child needs that child to already be supported. A leaf with no
     * children at all is its own implicit <cr>, so it is judged against its
     * own hasConfig().
     *
     * A branch -- a node with more than one child -- is supported only when
     * every ending reachable through it is; one bad ending alongside a good
     * one makes the node isPartiallySupported() instead. See that for the
     * mixed case.
     */
    bool isSupported() const { return flags & SUPPORTED; }

    /**
     * @brief True when some but not all endings reachable from here reach a
     * config write.
     *
     * Set when at least one reachable <cr> ends on a config write while at
     * least one other does not -- a mix of valid and invalid branches under
     * one command. Never set alongside isSupported(), which needs every
     * ending to qualify.
     */
    bool isPartiallySupported() const { return flags & PARTIALLY_SUPPORTED; }

    /**
     * @brief True when running this command enters a mode.
     *
     * Independent of hasConfig(): a mode change binds a field as well, and needs
     * it -- the bound container is where the mode's registry comes from --
     * unless hasModeChangeCarriesScope() says the caller's own scope carries
     * forward instead, in which case no field is bound.
     */
    bool hasModeChange() const { return (flags & MODE_CHANGE) && regExt != REGISTRY_EXT_NONE; }

    /**
     * @brief True when a mode change binds no field, entering with the
     * caller's current scope instead of resolving a new one.
     *
     * Set from the "carries_scope" property, only legal alongside a mode
     * change. `enable` is the model case: PrivilegedExec is a real mode, but
     * nothing about entering it names a field to bind -- the session simply
     * keeps writing wherever it already was.
     *
     * Only meaningful alongside hasModeChange(); mutually exclusive with
     * hasConfig() on that same node -- see TreeParser.cpp's KEY_MODE handling.
     */
    bool hasModeChangeCarriesScope() const { return flags & MODE_CHANGE_CARRIES_SCOPE; }

    /**
     * @brief True when running this command leaves the current mode.
     *
     * Unlike hasModeChange() this reads the flag alone. An exit names no mode --
     * where it lands is whatever the navigation stack was holding -- so it binds
     * no field and leaves regExt unclaimed.
     */
    bool hasModeExit() const { return flags & MODE_EXIT; }

    /**
     * @brief True when this command sets its field to a named enum member.
     *
     * regExt holds the member's own enum value, resolved by the flattener, so
     * running the command is a write rather than a second lookup. Implies
     * hasConfig(): the field is what the member's type was checked against.
     */
    bool hasEnumChange() const { return (flags & ENUM_CHANGE) && regExt != REGISTRY_EXT_NONE; }

    /**
     * @brief True when the enum member sets a bit rather than replacing a value.
     *
     * Only meaningful alongside hasEnumChange(). A bitmap field holds flags, so
     * sibling commands on one line accumulate -- `eigrp stub connected summary`
     * sets two bits of the one field, where a value field would keep the last.
     */
    bool hasEnumBitMap() const { return flags & ENUM_BITMAP; }

    /**
     * @brief True when this command rescopes the rest of its own line.
     *
     * A mode change moves the session; this moves only the write scope, and
     * only until the line ends -- `ip dhcp pool LAN dns-server 8.8.8.8` edits
     * the pool without leaving the mode the user is standing in.
     *
     * Implies hasConfig(), like a mode change does and for the same reason: the
     * bound field is where the new registry comes from. It needs no regExt,
     * since it names no mode -- the scope is the field itself.
     */
    bool hasRegistryChange() const { return flags & REGISTRY_CHANGE; }

    /**
     * @brief True when this command writes one member of a tuple-valued field.
     *
     * regExt holds the member's position in the tuple, which is a std::get
     * index. Several such commands on one line name members of the same entry,
     * so the executor stages them and inserts once rather than writing each.
     */
    bool hasTuple() const { return (flags & TUPLE_CHANGE) && regExt != REGISTRY_EXT_NONE; }

    /**
     * @brief True when this tuple write named its schema alone ("Schema::member"),
     * with no single registry/field to resolve it against at grammar-compile time.
     *
     * regId holds the schema's raw type hash instead of a packed registry/field
     * in this case -- see ambiguousSchemaHash(). Resolved at execution time
     * instead, against whichever concrete tuple write shares the line and the
     * same schema; see TupleStaging.hpp's line-level grouping.
     */
    bool hasAmbiguousTuple() const { return hasTuple() && (flags & AMBIGUOUS_TUPLE); }

    /**
     * @brief The schema this write names; only with hasAmbiguousTuple().
     */
    uint32_t ambiguousSchemaHash() const { return regId; }

    /**
     * @brief True when this tuple member is set to a named enum member.
     *
     * The tuple counterpart of hasEnumChange(). A keyword names the member and
     * the value both -- `in` says which member of DistributeList and that it is
     * IN -- so the node carries no token and the value is fixed at flatten time.
     */
    bool hasTupleEnum() const { return hasTuple() && (flags & TUPLE_ENUM); }

    /**
     * @brief The std::get index this command writes, in either tuple mode.
     */
    uint16_t tupleMember() const
    {
        return (flags & TUPLE_ENUM) ? static_cast<uint16_t>(regExt & TUPLE_ENUM_MASK)
                                    : regExt;
    }

    /**
     * @brief The enum member this tuple member is set to; only with hasTupleEnum().
     */
    uint16_t tupleEnumIndex() const
    {
        return static_cast<uint16_t>(regExt >> TUPLE_ENUM_BITS);
    }

    /**
     * @brief True when this command's value is held under a key rather than written.
     *
     * deferKeyId holds the key's flattener-numbered position, so two commands naming one key carry the same id and
     * the name never reaches the binary. Independent of hasConfig(), like hasResolver(): a node naming a field
     * resolves into it once the key resolves; one naming none inherits the field from the resolver its key pairs
     * with (e.g. filter-list's WORD, resolved by `in` or `out`). Until then the field keeps its declared default.
     */
    bool hasDeferred() const { return (flags & DEFERRED) && deferKeyId != REGISTRY_EXT_NONE; }

    /**
     * @brief True when this command supplies the value a deferred key waits on.
     *
     * The other half of hasDeferred(), numbered out of the same table so the ids
     * match. What it resolves is whatever deferred commands named the same key,
     * wherever in the grammar they sit.
     *
     * Whether it also writes somewhere is hasConfig()'s business, and the two
     * are independent. A resolver that binds no field exists only to supply a
     * value, so execution leaves it out of the walk and reads it by key; one
     * that binds a field is a command as well, and is walked in its place.
     */
    bool hasResolver() const { return (flags & RESOLVER) && deferKeyId != REGISTRY_EXT_NONE; }

    /**
     * @brief The key id this command defers under or resolves; only with either flag.
     */
    uint16_t deferKey() const { return deferKeyId; }

    /**
     * @brief True when using this member narrows the repeat set's re-offer by
     * name, rather than ending the set outright.
     *
     * The CSV in recurseExcludeId names siblings to drop, or -- when
     * hasRecurseInclude() also holds -- the only ones to keep. Both spellings
     * share the slot because a member carries at most one of them: naming what
     * survives and what does not at the same time is a contradiction the
     * flattener rejects rather than a combination to resolve here.
     */
    bool hasRecurseExclude() const { return (flags & RECURSE_EXCLUDE) && recurseExcludeId != STR_NONE; }

    /**
     * @brief True when this member's CSV is a keep-list rather than a drop-list.
     *
     * Only meaningful with hasRecurseExclude(), which owns the payload.
     */
    bool hasRecurseInclude() const { return (flags & RECURSE_INCLUDE) && hasRecurseExclude(); }

    /**
     * @brief Registry id of the bound field; meaningless unless hasConfig().
     */
    uint16_t fieldRegistryId() const { return static_cast<uint16_t>(regId >> REGISTRY_FIELD_ENUM_BITS); }

    /**
     * @brief Enum index within that registry; meaningless unless hasConfig().
     */
    uint32_t enumIndex() const { return regId & REGISTRY_FIELD_ENUM_MASK; }

    /**
     * @brief Builds a packed regId from a registry id and enum index.
     *
     * Both halves are asserted rather than masked. A registry id of 63 packs to
     * REGISTRY_NONE and an oversized index bleeds into the registry bits, so
     * either would decode as a different binding than the one requested --
     * silently, and only for grammars large enough to reach the limit.
     */
    static constexpr uint32_t packConfig(uint16_t registry, uint32_t index)
    {
        return (static_cast<uint32_t>(registry) << REGISTRY_FIELD_ENUM_BITS) | index;
    }
};

static_assert(sizeof(CommandNode) == 32, "CommandNode layout is the on-disk format");
static_assert(alignof(CommandNode) == 4, "CommandNode must stay 4-byte aligned in the mapping");

/**
 * @brief A cursor over one node of a CommandTree.
 * @ingroup COMMAND_TREE
 *
 * Pairs a tree pointer with two indices: @c index, the node's position as if no subtree were shared (so two cursors
 * reached by different paths never collide, even when they read the same stored CommandNode), and @c physical, where
 * that record actually lives. Every read goes through the tree, so a Command allocates nothing, is cheap to copy,
 * and must not outlive the tree it was taken from. A default-constructed Command is invalid and reads as the
 * synthetic `<cr>` leaf: see valid().
 */
class Command
{
public:
    Command() = default;

    /**
     * @brief False for a default-constructed cursor, e.g. an unbound config field.
     *
     * An invalid Command still reads as the synthetic `<cr>` leaf rather than failing: name() reports "<cr>",
     * size() is 0, and it has no children. Help output pushes one of these to mark a point where the command may end.
     */
    bool valid() const { return tree != nullptr; }
    explicit operator bool() const { return valid(); }

    Command(const Command&) = default;
    Command& operator=(const Command&) = default;

    /// @brief The underlying node, for callers that read flags directly.
    const CommandNode& node() const { return resolveNode(); }

    /**
     * @brief This cursor's node index, for callers storing a node compactly.
     *
     * The index is the node's pre-order position in the tree as if no subtree
     * were shared, so two cursors reached by different paths never share one even
     * when they read the same stored record. A @ref Token keeps one of these
     * rather than a whole cursor: every token on a line resolves against the same
     * tree, so the tree pointer would be the same eight bytes repeated. Pair it
     * back with the tree via @ref rebind.
     */
    uint32_t nodeIndex() const { return index; }

    /**
     * @brief Rebuilds a cursor from an index this tree produced.
     *
     * The inverse of @ref nodeIndex, found by walking down from the mode roots.
     * Only meaningful for an index that came from a cursor over @p tr; any other
     * index yields an invalid cursor when it is out of range.
     */
    static Command rebind(const CommandTree* tr, uint32_t idx);

    /// @brief True when this node carries a property flag; false when unbound.
    bool hasProp(CommandNode::Property) const;

    /// @brief True when "<cr>" is this node's only child, so the command ends here.
    bool hasExclusiveCR() const;

    /// @brief True when "<cr>" is among this node's children, so it may end here.
    bool hasCarriageReturn() const;

    /// @brief The keyword this node matches; "<cr>" for a default cursor.
    std::string_view name() const;

    /// @brief The help text shown beside the name; empty when none was written.
    std::string_view desc() const;

    /// @brief The enum value used for filling a enum field.
    uint32_t enumIdx() const;

    /// @brief The raw "member1,member2,..." payload of a `recurse_exclude`/`recurse_include`; empty when absent.
    std::string_view recurseExcludeCsv() const;

    /// @brief Number of children; zero for a leaf or a default cursor.
    size_t size() const;

    /// @brief A cursor on the nth child; invalid when @p i is out of range.
    Command at(size_t i) const;

    /// @brief This node followed by every ancestor up to the mode's synthetic root, nearest first; the root's name is empty.
    std::vector<Command> path() const;

    /// @brief Every ancestor up to the mode's synthetic root, nearest first; empty at the root.
    std::vector<Command> ancestors() const;

    /// @brief Nodes on path(), without building it.
    size_t depth() const;

    /// @brief True when @p other is this node or lies below it.
    bool contains(const Command& other) const
    {
        return tree && tree == other.tree && other.index >= index && other.index - index < resolveNode().expanded;
    }

    /// @brief Ordinal of the child named @p childName, or NPOS when absent.
    size_t find(std::string_view childName) const;

    static constexpr size_t NPOS = ~size_t{0}; ///< Returned by @ref find for a name that is not a child.

    class Iterator
    {
    public:
        Iterator(const Command* parent, uint32_t i, uint32_t virt) : parent(parent), i(i), virt(virt) {}
        Command operator*() const;
        Iterator& operator++();
        bool operator!=(const Iterator& o) const { return i != o.i; }
    private:
        const Command* parent;
        uint32_t i;
        uint32_t virt; ///< Index of child i; advanced by each child's expanded size.
    };

    Iterator begin() const { return Iterator(this, 0, index + 1); }
    Iterator end()   const { return Iterator(this, static_cast<uint32_t>(size()), 0); }

private:
    friend class CommandTree;
    friend class ModeEntry;
    Command(const CommandTree* tree, uint32_t index, uint32_t physical);

    const CommandNode& resolveNode() const;

    /// @brief Stored position of this node's nth child.
    uint32_t childPhysical(uint32_t ordinal) const;

    /// @brief Size of the nth child's subtree, counted as if nothing were shared.
    uint32_t childExpanded(uint32_t ordinal) const;

protected:
    const CommandTree* tree = nullptr;
    uint32_t index = 0;    ///< Pre-order position as if nothing were shared; what nodeIndex() returns.
    uint32_t physical = 0; ///< Where the record is stored; several indices may share one.
};
}

#endif // COMMAND_TREE_NODE_H
