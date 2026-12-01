/**
 * @file Executor.hpp
 * @brief Turns a resolved command into the config write it stands for.
 * @ingroup CLI_PARSER
 *
 * @defgroup CLI_PARSER CLI Execution
 * @ingroup CLI
 * @brief Resolves typed commands and applies them: config writes, actions and shows.
 */

#ifndef CLI_EXECUTOR_HPP
#define CLI_EXECUTOR_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "cli/session/Token.hpp"
#include "cli/modes/Context.hpp"

namespace cli
{
class TreeNavigator;
}

namespace cli::execution
{


/**
 * @brief Runs resolved commands against the live config.
 * @ingroup CLI_PARSER
 *
 * Parsing answers which command matched and what its arguments are. Execution resolves the
 * binding for the matched node through its regId and applies it.
 *
 * Bindings may write a field, enter a mode by resolving a child registry, or rescope writes
 * for the remainder of the line without changing the session's mode. For example,
 * `interface Vlan 10` resolves an instance from the list owned by the field, making it the
 * context for subsequent commands.
 *
 * Execution is separate from terminal interaction: it handles no input, output, help, or
 * completion. It holds no state between lines; the session's mode stack and context carry
 * everything needed.
 *
 * Commands are grouped by write scope before execution (see @ref orderByScope), so targets
 * do not depend on where a rescope appeared in the input. Typed order is preserved within
 * each group because bindings belong to keyword tokens.
 *
 * Each run dispatches according to its binding: mode changes, rescoping, field writes,
 * staged tuple members, bitmap flags, or no operation for routing-only keywords. Tuple
 * members are collected until their scope block ends, then committed at each scope
 * boundary and at the end of the line.
 */
class Executor
{
public:

    /**
     * @brief A write scope: the registry pointer and which registry it is.
     *
     * The two travel together everywhere the pointer is not used on the spot,
     * because a void* on its own cannot be checked against the registry a
     * command claims -- which is the whole point of carrying the id.
     */
    struct Scope
    {
        void* ptr = nullptr;
        uint16_t registry = Context::NO_REGISTRY;
    };

    /**
     * @brief Which scope of a line a token is written in.
     *
     * Rescopes are numbered in the order the line names them, since each one
     * resolves its field out of the scope before it and so has to run in that
     * order. A mode change is not part of that sequence -- it is last whatever
     * else the line did -- so it says so on its own field rather than by
     * holding a reserved index, which would make it the same value as a
     * rescope that counted far enough.
     *
     * This is the sort comparator, so @ref operator< has to stay a strict weak
     * ordering: compare the fields in one fixed order, most significant first,
     * and let a new dimension join that sequence rather than cut across it.
     */
    struct Block
    {
        bool isMode = false;
        uint32_t index = 0;

        bool operator<(const Block& o) const
        {
            if (isMode != o.isMode) return !isMode;
            return index < o.index;
        }
    };

    /**
     * @brief Binds an executor to the session state it runs against.
     *
     * Both are held by reference and outlive it; see the class doc on why one
     * instance serves the whole session.
     *
     * @param n Mode stack, for commands that enter or leave a mode.
     * @param c Execution context, pointing at the registry being written.
     */
    Executor(TreeNavigator& n, Context& c)
        : nav(n), ctx(c)
    {}

    /**
     * @brief Runs one resolved command against the active registry.
     *
     * The registry is not a parameter: @p ctx already points at the live config for
     * the current mode, and the mode stack repoints it on every transition. Applying
     * a field therefore needs nothing the context does not already carry.
     *
     * The negate/default flags are copied onto the context rather than passed along,
     * because the appliers read them from there -- a bool field toggles off, and a
     * `default` restores the registry default -- and the context is what they get.
     *
     * Deferred values are resolved before the walk begins, since a command that
     * holds its value under a key may be read before the command supplying it.
     * The line is then grouped by write scope, so the run loop below sees the
     * blocks in the order they have to run rather than the order they were
     * typed -- @ref orderByScope has the why.
     *
     * @param tokens The matched line: every token the parse produced, each
     *               carrying the tree node it resolved to.
     * @return False as soon as a step fails, which abandons the rest of the
     *         line; writes already applied are kept.
     */
    bool execute(std::span<Token> tokens);

private:

    /// @brief True while a line that ends in a show runs: traversals look entries up and never create them.
    bool lookupOnly = false;

    /// @brief The entries of an owned list a show left unnamed when it did not name exactly one, with their registry id.
    std::vector<std::pair<void*, uint16_t>> unnamedEntries;

    /// @brief True when that list held no entry at all.
    bool unnamedListEmpty = false;

    /// @brief The entry the current run of a fanned-out show is pinned to; null outside one.
    std::pair<void*, uint16_t> pinnedEntry{nullptr, 0};

    /// @brief One `recursive` set this walk is inside, and the scope each of its members starts from.
    struct RepeatSet
    {
        tree::Command set;       ///< The `recursive` node; its children are the members.
        bool entered = false;    ///< True once a member was reached, which is when @ref scope is taken.
        Scope scope;             ///< The write scope the set's first member started in.
        uint8_t pendingField = Context::NO_FIELD; ///< The pending list entry that went with @ref scope.
    };

    /// @brief The sets this walk is inside, outermost first.
    std::vector<RepeatSet> repeats;

    /**
     * @brief Called for each word in turn, before it runs: puts a member of a `recursive` set back in the set's scope.
     *
     * Members of a set may be typed in any order, so each has to start where the first did, whatever the ones
     * before it traversed into. Which words are members comes from the grammar alone.
     *
     * @param word   The word about to run.
     * @param staged Tuple members not yet written; committed first if the scope has to move.
     * @return False if committing them failed.
     */
    bool followRepeatSets(const Token& word, std::vector<Token*>& staged);

    /// @brief The last word the line typed, <cr> aside; what a `no` line ends on.
    const Token* lastWord = nullptr;

    /**
     * @brief Resets the fields a `no` or `default` line left unnamed by ending on a `negate_all` keyword.
     *
     * Such a line stops before the value, so the keyword's own children say which fields it meant. Only
     * fields bound directly under it, in the scope the line reached, are reset.
     *
     * @param word The last word of the line.
     */
    void resetBelow(const Token& word);

    /// @brief One walk of a line; @ref execute repeats it per entry when a show names none or several.
    bool executeOnce(std::span<Token> tokens);

    /**
     * @brief Writes the tuples staged so far, and empties the staging list.
     *
     * Called wherever the write scope is about to move, and once when the line
     * runs out. A tuple is assembled from members named across a block and
     * cannot be written until the block ends, but it must not outlive it
     * either: the members named one scope's entry, and by the next command
     * that scope is gone.
     *
     * @param staged Tuple member tokens staged so far; emptied.
     * @return False if any staged tuple failed; true when nothing was staged.
     */
    bool commitStaged(std::vector<Token*>& staged);

    /**
     * @brief Groups the line into the scopes its commands write to.
     *
     * A line is written in whatever order reads well -- `router eigrp 1 vrf RED
     * network 10.0.0.0 redistribute static` names two scopes and moves between
     * them wherever the phrasing put the move. Executing in that order makes
     * every command's target depend on which rescopes happen to precede it,
     * which is why a tuple named across a rescope used to commit into the wrong
     * registry.
     *
     * So the line is grouped before it is run: everything writing the current
     * scope first, then each rescope with the commands it introduced, then mode
     * changes last. What a command writes then depends on the block it is in
     * rather than on where the phrasing put it.
     *
     * The grouping is stable, so within a block the line order is untouched --
     * which is what keeps a run's value tokens behind the keyword that binds
     * them, and the members of one tuple in the order they were typed.
     *
     * Mode changes go last because they are the one move that outlives the
     * line. Anything after one would be written in the entered mode rather than
     * the mode the line was typed in, so there is nothing that may follow.
     *
     * @param toks The line's paired tokens; reordered in place.
     */
    void orderByScope(std::vector<Token*>& toks);

    /**
     * @brief Resolves the bound field and enters the mode it leads to.
     *
     * The field is what says which registry the new mode edits, so it is found
     * first: an owned list needs a key to pick an instance, a container is a
     * single scope and needs none. Which of the two it is decides whether a key
     * token is looked for at all, so the field leads and the key follows.
     *
     * The *last* bound token in the run is the one that names the field, not
     * the first. A placeholder expands to a keyword and its value -- Vlan then
     * 10 -- and the binding rides the deepest node the parse reached, so an
     * earlier token in the same run is a step on the way rather than the
     * destination.
     *
     * Entering is insert-or-return, matching the config path -- `interface Vlan
     * 10` enters Vlan 10 whether or not it has been configured before.
     *
     * @p retTo is where `exit` comes back to. It is passed in rather than read
     * from the context because a rescope earlier on the same line may have moved
     * ctx.ctx already, and the binding below has to be resolved against that
     * moved pointer while the return frame has to hold the one the line started
     * on -- see @ref RegistryScope::release.
     *
     * @param toks The run that binds the mode's field, with any key for it.
     * @param retTo Write scope that `exit` returns to.
     * @return False if nothing in the run binds a mode or the mode was not entered.
     */
    bool handleModeChange(std::span<Token*> toks, Scope retTo);

    /**
     * @brief Leaves the current mode, or every mode, without writing anything.
     *
     * The mirror of @ref handleModeChange and deliberately much less work: an
     * exit resolves no field, because where it lands is whatever the navigation
     * stack was already holding rather than something the command names.
     *
     * `end` unwinds every configuration mode where `exit` steps back one, so it
     * stops at the first mode that is not one -- PrivilegedExec, normally --
     * rather than at the bottom of the stack. Which of the two this is comes
     * from the command's name rather than a flag: both are the same kind of node
     * to the tree, and the grammar has one spelling for each.
     *
     * @param t The `exit` or `end` token; null is treated as `end`.
     * @return For `exit`, whether a mode was popped; true for `end`.
     */
    bool handleModeExit(Token* t);

    /**
     * @brief Restores the context's write scope when the line ends.
     *
     * A rescope is confined to the command that asked for it, so it cannot be
     * left to the next line to undo: an early return out of the run loop is a
     * normal outcome, and the session would go on writing to a config registry it
     * never entered.
     *
     * Armed rather than always-on, because a mode change moves the very same
     * pointer and is *supposed* to outlive the line. Restoring unconditionally
     * would undo every `interface Gi1` the moment it finished.
     */
    class RegistryScope
    {
    public:
        explicit RegistryScope(Context& c)
            : ctx(c), entry(c.ctx), entryReg(c.ctxRegistry) {}

        ~RegistryScope() { if (armed) ctx.rescope(entry, entryReg); }

        /// @brief Called before rescoping, so a half-applied one still reverts.
        void arm() { armed = true; }

        /// @brief Gives up the saved scope, for a command that moves it for good.
        void disarm() { armed = false; }

        /**
         * @brief Hands back the pre-rescope scope and stops tracking.
         *
         * A mode change on a rescoped line needs both pointers, for different
         * things. Its binding lives in the registry the rescope moved to --
         * `router eigrp 1` reads ROUTER_EIGRP out of the VRF that `eigrp`
         * selected -- so ctx.ctx has to still be the rescoped one when the
         * field is resolved. But the frame `exit` comes back to has to be the
         * pointer the line started on, or popMode restores a registry whose type
         * no longer matches the mode it claims.
         *
         * So the rescope is not undone here, only surrendered: the caller is
         * taking over responsibility for the saved pointer and passes it to the
         * mode change to be pushed in ctx.ctx's place.
         *
         * @return The write scope as it stood before any rescope on this line.
         */
        Scope release()
        {
            armed = false;
            return {entry, entryReg};
        }

        RegistryScope(const RegistryScope&) = delete;
        RegistryScope& operator=(const RegistryScope&) = delete;

    private:
        Context& ctx;
        void* entry;
        uint16_t entryReg;
        bool armed = false;
    };

    /**
     * @brief Points the rest of the line at the container the run's "traverse" names.
     *
     * The same resolution a mode change does -- a container is one scope, an
     * owned list needs a key to pick an instance -- but it stops there. The mode
     * stack and the grammar cursor are untouched, so the session stays where it
     * was standing and only the write scope moves.
     *
     * A `no` line removes a keyed entry only when it ends on the entry's key. With more
     * words after it, the entry is entered, never created, and those words are what is negated.
     *
     * @param toks The traverse run.
     * @return False if nothing in the run traverses or the scope was not moved.
     */
    bool handleTraverse(std::span<Token*> toks);

    /**
     * @brief Renders the show format a "show" node names, against the caller's current scope.
     *
     * The node carries only a format name hash (CommandNode::showFormatHash(), see
     * hasShow()); which live object it reads comes from ctx's current scope, resolved
     * against config::RegistryEntries the same way handleTraverse resolves a container
     * -- see execution::handleShow (ShowExecutor.hpp) for that walk. The words handed on
     * are those of @p line from the first token of @p run to its end: a keyword is hashed,
     * to pick among the format's cmd/if-cmd sections, and a pattern's text stays as typed,
     * for the format to read as `${arg}`.
     *
     * @param run  The run of show tokens; nextBound's span in execute().
     * @param line Every token of the line once its deferred words are paired, in typed order.
     * @return False if @p run is empty; otherwise what execution::handleShow reports.
     */
    bool handleShow(std::span<Token*> run, std::span<Token*> line);

    /**
     * @brief Applies a run of flags to the one bitmap field they share.
     *
     * The run is resolved through its first token, since every token in it
     * binds the same field by construction; the rest contribute only their
     * members.
     *
     * @param toks The run of flag tokens.
     * @return True once the flags are applied; false otherwise.
     */
    bool handleBitMapFlags(std::span<Token*> toks);

    /**
     * @brief Writes a run of tokens into the field its head node binds.
     *
     * Normally that is one token. A field whose type is spelled with two words,
     * such as an address and its mask, binds only on the first and reads the
     * second from the run behind it -- which token count a field wants is a
     * property of its type, so only the visit below can decide it.
     *
     * @param toks The run of value tokens.
     * @return True if the field was written; false otherwise.
     */
    bool handleValueChange(std::span<Token*> toks);

    TreeNavigator& nav;
    Context& ctx;
};
}

#endif // CLI_EXECUTOR_HPP
