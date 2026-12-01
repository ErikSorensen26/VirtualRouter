/**
 * @file TraversalContext.hpp
 * @brief The state of one walk through the command tree, one word at a time.
 * @ingroup CLI_RUNTIME
 */

#ifndef TRAVERSAL_CONTEXT_HPP
#define TRAVERSAL_CONTEXT_HPP

#include <algorithm>
#include <cctype>
#include <regex>

#include <Global.h>

#include "CliSession.h"
#include "CliEngine.h"
#include "CliUtils.h"
#include "cli/session/Token.hpp"
#include "command/tree/nodes/Command.h"
#include "command/tree/nodes/ModeEntry.h"

namespace cli
{
inline static bool isVolatile(std::string_view p)
{
    return matchVolatilePattern(p) != P_NONE;
}

/**
 * @brief Tracks the cursor and state of one command-tree traversal.
 * @ingroup CLI_RUNTIME
 *
 * Each word selects a node whose children become the next candidates. TraversalContext tracks the current position,
 * matches and viability of the line. It borrows the engine, mode entry and words; none may outlive its owner.
 *
 * ## Matching
 * Keywords match by name, exact before prefix (`int` matches `interface`). Only if no keyword matches does
 * matchPattern() validate placeholder nodes such as `WORD`, `A.B.C.D` and `<0-9>`. validateCommand() excludes
 * placeholders from name matching so their descriptive names cannot be entered as literal values.
 *
 * ## Exact and prefix matches
 * An exact match may also prefix longer commands: `ip` matches itself and starts `ipv6`. Execution selects the exact
 * match, while help and tab retain all prefix candidates. `prefixMatches` stores
 * the candidates.
 *
 * ## Repeat sets
 * A `recursive` parent allows its children in any order, tracking used siblings in a bitmask. Used children disappear
 * unless marked `multi_use`. RepeatFrame supports at most @ref cli::tree::MAX_TRACKED_SIBLINGS siblings.
 *
 * Repeat sets normally resume at the branch's last `<cr>`. Earlier re-entry requires `recurse`, since the tree alone
 * cannot distinguish a command-ending node from one that continues deeper. See rejoinsRepeatSet().
 *
 * Execution, help and tab share the traversal but handle ambiguity differently. `inputMode` determines whether an
 * ambiguous prefix is an error or an expected result.
 */
struct TraversalContext
{
    CliEngine& engine;

    bool negateMode = false;  ///< The line began with `no`.
    bool defaultMode = false; ///< The line began with `default`.

    /// @brief How the last word matched its node, loosest first.
    enum class MatchState
    {
        NONE,    ///< No candidate matched at all.
        PATTERN, ///< Matched a placeholder (WORD, A.B.C.D, a numeric range, ...) by validating the value.
        PARTIAL, ///< A prefix of a keyword; returned by validateCommand() but never stored in matchState.
        EXACT    ///< A keyword in full; returned by validateCommand() but never stored in matchState.
    } matchState = MatchState::NONE;

    /// @brief Whether the line is still being walked, finished, or has failed.
    enum class CommandState
    {
        IN_PROGRESS, ///< More words may still extend the command.
        COMPLETE,    ///< The command can end here; execution may run it.
        INVALID,     ///< The last word matched nothing; never assigned.
        AMBIGUOUS    ///< An ambiguous prefix; never assigned.
    } commandState = CommandState::IN_PROGRESS;

    /// @brief Why the line is being walked, which decides whether an ambiguous or unmatched word is an error.
    enum class InputMode
    {
        NORMAL, ///< Resolving the line to run it; an ambiguous or unmatched word is an error.
        HELP,   ///< Listing options for `?`; ambiguity is the expected case, not an error.
        TAB,    ///< Completing the current word; treated like HELP.
        LINE    ///< Reading the rest of the line verbatim, once a LINE placeholder has matched.
    } inputMode = InputMode::NORMAL;


    tree::ModeEntry& currentMode;
    tree::Command currentDirectory;

    /**
     * @brief A repeatable set the walk returns to once a branch ends.
     *
     * Members are spent as they are used: after "metric 100" completes, the set
     * comes back without "metric". A child marked `multi_use` is the exception
     * and stays on offer for as long as the user keeps typing.
     */
    struct RepeatFrame
    {
        tree::Command set;          // The sibling set to return to.
        uint64_t used = 0;          // Bit per consumed sibling.
        bool excludeAll = false;    // A `recurse_exclude_all` member was used: no more offers.
        bool showAll = false;       // A `recurse_show_all` member was used: `recurse_hide` is waived.
        std::vector<std::string_view> excludedNames; // Named by `recurse_exclude` members used so far.
        std::vector<std::string_view> includedNames; // The surviving keep-list of the `recurse_include` members used so far.
        bool included = false;      // A `recurse_include` member was used: includedNames is in force, empty or not.
    };
    std::vector<RepeatFrame> repeatStack;

    std::string_view previousMatch;
    std::string_view currentPattern;
    std::string_view endCmdStr;

    /**
     * @brief The node the end-of-command marker matched, where one did.
     *
     * The marker itself carries no binding, but the `<cr>` leaf it stands for is
     * an ordinary node with its own flags, and a `resolver` is spelled there:
     * the end of the line is the one point that means the command is finished
     * rather than merely passed through. Kept beside @ref endCmdStr, which
     * already records the same node's name, so the token built from the marker
     * can carry the node instead of resolving nothing.
     */
    tree::Command endCmdNode;

    /**
     * @brief Every candidate the last word is a prefix of.
     *
     * Includes an exact match and anything extending it, so "ip" yields both
     * `ip` and `ipv6`. Help and tab list these; execution instead takes the
     * single winner, since typing `ip` should run `ip` rather than report an
     * ambiguity with `ipv6`.
     */
    std::vector<tree::Command> prefixMatches;

    bool eoc = false;            ///< End of command.
    bool err = false;            ///< The walk hit an error.
    bool nwh = false;            ///< Next-word help: the line ended in a space before `?`.
    bool exactWordMatch = false; ///< The last resolved word matched a keyword exactly.

    /// @brief Starts a walk at the root of @p mode's command list.
    TraversalContext(CliEngine& e, tree::ModeEntry& mode)
        : engine(e), currentMode(mode), currentDirectory(mode.commands())
    {}

    /// @brief True while more words may still extend the command.
    bool isRunning()         const { return commandState == CommandState::IN_PROGRESS; }
    /// @brief True once the command can end where the walk has reached.
    bool isCommandValid()    const { return commandState == CommandState::COMPLETE; }
    /// @brief True in the INVALID state, which nothing assigns.
    bool isCommandInvalid()  const { return commandState == CommandState::INVALID; }
    /// @brief True when the walk is for `?` or tab, where ambiguity is expected rather than an error.
    bool isHelpActive()      const { return inputMode == InputMode::HELP || inputMode == InputMode::TAB; }
    /// @brief True once a LINE placeholder has matched and the rest of the line is read verbatim.
    bool isLineActive()      const { return inputMode == InputMode::LINE; }
    /// @brief True when matchState is EXACT or PATTERN; only PATTERN is ever stored.
    bool isMatchSuccessful() const { return matchState == MatchState::EXACT || matchState == MatchState::PATTERN; }
    /// @brief True when matchState is EXACT, which nothing stores; see @c exactWordMatch.
    bool isMatchExact()      const { return matchState == MatchState::EXACT; }
    /// @brief True when the last word matched a placeholder rather than a keyword.
    bool isPatternMatching() const { return matchState == MatchState::PATTERN; }

    /**
     * @brief Splits a raw input line into words.
     *
     * Splits on whitespace. A `?` or a tab ends the split early and becomes a word of its own — even mid-word, so
     * "sh?" yields "sh" and "?" — since either means the rest of the line is a request for help rather than more input.
     *
     * @param line The raw line, such as from the terminal.
     * @return The words, as views into @p line; they do not outlive it.
     */
    std::vector<std::string_view> tokenize(const std::string& line)
    {
        std::vector<std::string_view> tokens;
        size_t start = 0;
        bool inToken = false;

        auto pushToken = [&](size_t end)
        {
            if (inToken)
            {
                tokens.emplace_back(line.data() + start, end - start);
                inToken = false;
            }
        };

        for (size_t i = 0; i < line.size(); ++i)
        {
            char ch = line[i];

            if (ch == '?' || ch == '\t')
            {
                pushToken(i);
                tokens.emplace_back(&line[i], 1);
                return tokens;
            }

            if (std::isspace(static_cast<unsigned char>(ch)))
            {
                pushToken(i);
            }
            else
            {
                if (!inToken)
                {
                    start = i;
                    inToken = true;
                }
            }
        }

        pushToken(line.size());
        return tokens;
    }

    /**
     * @brief Widens a token to run from its own start to the end of the line, for a LINE value read verbatim.
     *
     * Nothing calls this.
     *
     * @param line  The raw line the token was cut from.
     * @param token The token to replace with the wider view; left alone if the start would fall past the line.
     * @param help  True to start the view one character later, dropping the first character.
     */
    void extendLineToken(const std::string& line, std::string_view& token, bool help)
    {
        size_t offset = static_cast<size_t>(token.data() - line.data());
        if (help) offset++; // Increment to shave help command off the end
        if (offset > line.size()) return;
        token = std::string_view(line.data() + offset, line.size() - offset);
    }

    /**
     * @brief Advances the walk by one word and returns the candidates for the next.
     *
     * Resolves @p userInput against the children of @c currentDirectory (and, inside a repeat set, the set's own
     * still-available members), by name first and then, failing that, by pattern (see matchPattern()). Updates every
     * piece of state a caller might ask about afterwards: @c matchState, @c commandState, @c eoc, @c endCmdNode,
     * @c prefixMatches, the repeat stack, and @c err. On success it also advances @c currentDirectory into the
     * matched node.
     *
     * @param userInput   The word just typed, or `?` / tab for help and completion.
     * @param prevCommands The command the previous word resolved to, if any; used to test `no`/`default` negation.
     * @return The candidates for the next word. Empty when the walk has ended (an exact end-of-command word, an
     *         error, or nothing left to offer).
     */
    std::vector<tree::Command> availableAt(std::string_view userInput, std::vector<tree::Command>& prevCommands)
    {
        tree::Command* prevCmd = prevCommands.empty() ? nullptr : &prevCommands.front();

        if (err) return {};

        eoc = false;
        endCmdNode = {};
        exactWordMatch = false;

        bool addCarriage = false;
        if ((negateMode || defaultMode) && prevCmd)
        {
            bool negateAll = false;
            addCarriage = hasProp(*prevCmd, tree::CommandNode::NEGATE,
                                  tree::CommandNode::NEGATE_ALL, negateAll);

            if (negateAll)
            {
                // Nothing but the end of the line may follow.
                if (userInput != "?" && userInput != "\t") err = true;
                return {{}};
            }
        }

        bool inRepeat = false;
        std::vector<tree::Command> repeatRest;
        if (!repeatStack.empty() && rejoinsRepeatSet(currentDirectory))
        {
            repeatRest = repeatOptions();
            inRepeat = true;
        }

        std::vector<tree::Command> available;
        std::optional<tree::Command> matchNode;
        bool hasExact = false;
        int matchCount = 0;

        std::vector<tree::Command> candidates;

        auto addCandidate = [&](const tree::Command& c)
        {
            if (c.name() == CARRIAGE_RETURN) return;
            for (const tree::Command& seen : candidates)
                if (seen.name() == c.name()) return;
            candidates.push_back(c);
        };

        if (inRepeat)
        {
            for (const tree::Command& c : repeatRest) addCandidate(c);
            for (const tree::Command& c : currentDirectory) addCandidate(c);

            // Each source arrives sorted, but concatenating two sorted runs
            // does not, and the merged set is one list to the user.
            std::stable_sort(candidates.begin(), candidates.end(),
                [](const tree::Command& a, const tree::Command& b)
                { return a.name() < b.name(); });
        }
        else for (const auto& c : currentDirectory)
            candidates.push_back(c);

        const bool isMarker = userInput == "?" || userInput == "\t";
        if (!isMarker) prefixMatches.clear();

        for (const auto& cmd : candidates)
        {
            if (shouldHide(cmd, negateMode || defaultMode)) continue;

            std::string_view cmdName = cmd.name();

            MatchState state = validateCommand(cmdName, userInput);

            if (state >= MatchState::PATTERN && cmdName.size() >= userInput.size())
            {
                if (state >= MatchState::PARTIAL && !hasExact)
                    matchNode = cmd, ++matchCount;
                if (state == MatchState::EXACT)
                {
                    hasExact = true;
                    exactWordMatch = true;
                }

                if (state >= MatchState::PARTIAL && !isMarker) prefixMatches.push_back(cmd);
            }
            available.push_back(cmd);
        }

        if (matchCount == 0 && !hasExact)
        {
            for (const auto& cmd : candidates)
            {
                std::string_view name = cmd.name();
                if (matchPattern(userInput, name))
                {
                    matchNode = cmd;
                    matchCount = 1;
                    if (cmd.size() == 0) { eoc = true; endCmdNode = cmd; }
                    break;
                }
            }
        }

        // One ending, however many of the merged sources spelled it.
        if (inRepeat) available.push_back({});
        else if (addCarriage) available.push_back({});
        if (hasExact) matchCount = 1;

        if (matchCount == 1)
        {
            const tree::Command& owner = inRepeat ? repeatStack.back().set : currentDirectory;
            size_t ordinal = owner.find(matchNode->name());
            if (ordinal != tree::Command::NPOS)
            {
                if (inRepeat)
                {
                    if (ordinal < tree::MAX_TRACKED_SIBLINGS)
                        repeatStack.back().used |= (uint64_t{1} << ordinal);
                }
                else markRepeatUsed(owner, ordinal);
            }

            if (!repeatStack.empty())
                applyRecurseFlags(repeatStack.back(), matchNode.value());

            if (matchNode->size() != 0)
                currentDirectory = matchNode.value();

            // A `no` line may stop at a keyword that says so, short of the value the plain line needs.
            const bool negatedEnd = (negateMode || defaultMode)
                && (matchNode->hasProp(tree::CommandNode::NEGATE) || matchNode->hasProp(tree::CommandNode::NEGATE_ALL));

            commandState = currentDirectory.hasCarriageReturn() || matchNode->size() == 0 || negatedEnd
                         ? CommandState::COMPLETE
                         : CommandState::IN_PROGRESS;

            if (hasExact) return { matchNode.value() };
        }
        else if (!isMatchSuccessful() && (matchCount != 1 || matchNode->size() != 0))
        {
            if (!(isHelpActive() && matchCount > 1))
                err = true;
        }
        else if (hasExact && matchNode->size() == 0 && !userInput.empty() &&
            !((negateMode && userInput == "no") || (defaultMode && userInput == "default")))
        {
            endCmdStr = matchNode->name();
            endCmdNode = matchNode.value();
            eoc = true;
            return {};
        }
        else { eoc = false; endCmdNode = {}; }

        if (!matchCount && !userInput.empty() && err && userInput != "?" && userInput != "\t")
            return {};
        // matchCount of 0 means nothing matched, so there is no node to inspect.
        if (!matchCount && (!matchNode || matchNode->size() == 0)
            && userInput != "?" && userInput != "\t" && !isPatternMatching())
            return {};
        return available;
    }

    /**
     * @brief Tests a word against one placeholder pattern.
     *
     * Dispatches on the placeholder's name to the matching validator (matchWord(), the IP/MAC/numeric-range checks
     * in cli::utils, or LINE's unconditional match). On success it records the match in @c currentPattern and
     * @c matchState, and for LINE also switches @c inputMode to read the rest of the line verbatim.
     *
     * @param input   The word, or for LINE the rest of the line.
     * @param pattern The placeholder's name, such as "WORD", "A.B.C.D" or "LINE".
     * @return True when @p input satisfies @p pattern. Always false for `?` or tab, and when no earlier keyword has
     *         matched (@c previousMatch empty), since a pattern never opens a command on its own.
     */
    bool matchPattern(std::string_view input, std::string_view pattern)
    {
        if (previousMatch.empty() || input == "?" || input == "\t")
            return false;

        auto accept = [&](bool lineMode = false)
        {
            currentPattern = pattern;
            matchState = MatchState::PATTERN;
            if (lineMode) inputMode = InputMode::LINE;
        };

        if (pattern == "WORD" && matchWord(input, previousMatch))
        {
            accept();
            return true;
        }

        if (pattern == "Hex-string" && cli::utils::isHexString(input))
        {
            accept();
            return true;
        }

        if (pattern == "LINE")
        {
            accept(true);
            return true;
        }

        if (pattern == "A.B.C.D" && cli::utils::isIPv4Address(input))
        {
            accept();
            return true;
        }

        if (pattern == "A.B.C.D/nn" && cli::utils::isIPv4AddressWithMask(input))
        {
            accept();
            return true;
        }

        if ((pattern == "X:X:X:X::X" && cli::utils::isIPv6Address(input)) ||
            (pattern == "X:X:X:X::X/<0-128>" && cli::utils::isIPv6AddressWithMask(input)))
        {
            accept();
            return true;
        }

        if (pattern == "H.H.H" && cli::utils::isMACAddress(input))
        {
            accept();
            return true;
        }

        if (cli::utils::matchNumericRange(input, pattern))
        {
            accept();
            return true;
        }

        return false;
    }

private:

    // AVAILABLE AT HELPERS

    /**
     * @brief Reads a negate property off @p cmd.
     *
     * @param cmd  Command node to inspect.
     * @param a    The plain property, e.g. @c NEGATE.
     * @param aAll The whole-subtree variant, e.g. @c NEGATE_ALL.
     * @param[out] all Set when @p aAll is present: the command negates its whole
     *                 subtree at once, so the walk ends here and no children follow.
     * @return Whether @p a alone is present.
     */
    static bool hasProp(const tree::Command& cmd, tree::CommandNode::Property a,
                        tree::CommandNode::Property aAll, bool& all)
    {
        if (cmd.hasProp(aAll)) { all = true; return false; }
        all = false;
        return cmd.hasProp(a);
    }

    static bool shouldHide(const tree::Command& cmd, bool negate)
    {
        return (negate && cmd.hasProp(tree::CommandNode::NEGATE_HIDE)) ||
               (!negate && cmd.hasProp(tree::CommandNode::NEGATE_SHOW));
    }

    /**
     * @brief Whether a sibling set may be returned to once a branch ends.
     *
     * Repeating describes the set rather than any one member, so it is read off
     * the parent. What a member does inside a repeating set -- spent on use, or
     * `multi_use` and offered again -- is the child's own business.
     *
     * @param set Parent of the sibling set.
     * @return True if the set may be returned to.
     */
    static bool isRepeatable(const tree::Command& set)
    {
        return set.hasProp(tree::CommandNode::RECURSIVE);
    }

    /**
     * @brief Whether the walk has reached a point the active repeat set returns at.
     *
     * An exclusive `<cr>` is the end of the branch and always rejoins. A node
     * that ends a command but continues deeper only rejoins when marked
     * `recurse`, and must still carry a `<cr>`: the re-offer includes one, which
     * on an incomplete command would offer an ending that does not exist.
     *
     * @param at Node the walk has reached.
     * @return True if the repeat set is offered again here.
     */
    static bool rejoinsRepeatSet(const tree::Command& at)
    {
        if (at.hasExclusiveCR()) return true;
        return at.hasProp(tree::CommandNode::RECURSE) && at.hasCarriageReturn();
    }

    /**
     * @brief Splits a `recurse_exclude` payload on commas into bare names.
     *
     * No trimming beyond the split: a grammar author who writes "a, b" gets a
     * name with a leading space that will never match a sibling, silently --
     * the CSV is written by hand right beside the sibling names it must match,
     * so a strict split makes a typo visible instead of forgiving it.
     *
     * @param out Receives the names.
     * @param csv The comma-separated payload.
     */
    static void appendExcludedNames(std::vector<std::string_view>& out, std::string_view csv)
    {
        size_t start = 0;
        while (start <= csv.size())
        {
            size_t comma = csv.find(',', start);
            size_t end = (comma == std::string_view::npos) ? csv.size() : comma;
            if (end > start) out.push_back(csv.substr(start, end - start));
            if (comma == std::string_view::npos) break;
            start = comma + 1;
        }
    }

    /**
     * @brief Intersects the frame's keep-list with one `recurse_include` CSV.
     *
     * The first such member seeds the list; each later one narrows it, since a
     * name absent from either CSV is a name that member did not keep. Narrowing
     * to nothing is a legitimate outcome and not the same as never having
     * included -- @ref RepeatFrame::included is what separates the two -- so the
     * empty result stands and ends the set.
     *
     * @param f Repeat frame whose keep-list is narrowed.
     * @param csv One member's `recurse_include` payload.
     */
    static void intersectIncludedNames(RepeatFrame& f, std::string_view csv)
    {
        std::vector<std::string_view> names;
        appendExcludedNames(names, csv);

        if (!f.included)
        {
            f.includedNames = std::move(names);
            f.included = true;
            return;
        }

        std::erase_if(f.includedNames, [&](std::string_view kept)
        {
            return std::find(names.begin(), names.end(), kept) == names.end();
        });
    }

    /**
     * @brief Folds a just-used member's `recurse_*` properties into its frame.
     *
     * `recurse_exclude_all` and `recurse_show_all` are one-way switches for the
     * rest of the line: once a member carrying either is used, the frame stays
     * that way regardless of what else follows. `recurse_exclude` instead
     * accumulates: every used member's named siblings add to the drop set,
     * they never remove from it.
     *
     * `recurse_include` is the dual and narrows the same way round: it seeds a
     * keep-list that later members can only shrink. Exclude still wins where
     * the two name the same sibling -- a drop is never undone -- so the two are
     * applied independently and both consulted in @ref repeatOptions.
     *
     * @param f Repeat frame to update.
     * @param child The member just used.
     */
    static void applyRecurseFlags(RepeatFrame& f, const tree::Command& child)
    {
        if (child.hasProp(tree::CommandNode::RECURSE_EXCLUDE_ALL)) f.excludeAll = true;
        if (child.hasProp(tree::CommandNode::RECURSE_SHOW_ALL)) f.showAll = true;

        if (child.node().hasRecurseInclude())
            intersectIncludedNames(f, child.recurseExcludeCsv());
        else if (child.node().hasRecurseExclude())
            appendExcludedNames(f.excludedNames, child.recurseExcludeCsv());
    }

public:
    /**
     * @brief Marks one member of a repeat set as used, starting a frame unless the innermost one is for the same set.
     *
     * Called by @ref availableAt when the matched member is not from the active repeat set. Does nothing for a set that
     * is not repeatable, or for an ordinal at or past MAX_TRACKED_SIBLINGS.
     *
     * @param set     The sibling set @p ordinal belongs to.
     * @param ordinal Position of the used member within @p set.
     */
    void markRepeatUsed(const tree::Command& set, size_t ordinal)
    {
        if (!isRepeatable(set)) return;
        if (ordinal >= tree::MAX_TRACKED_SIBLINGS) return;

        if (!repeatStack.empty()
            && repeatStack.back().set.nodeIndex() == set.nodeIndex())
        {
            repeatStack.back().used |= (uint64_t{1} << ordinal);
            applyRecurseFlags(repeatStack.back(), set.at(ordinal));
            return;
        }
        repeatStack.push_back({set, uint64_t{1} << ordinal});
        applyRecurseFlags(repeatStack.back(), set.at(ordinal));
    }

    /**
     * @brief The still-available members of the innermost repeat set.
     *
     * Empty when no set is active. A member is spent once used, so a clause
     * cannot be given twice on one line; `multi_use` exempts the few that may.
     *
     * @return The members, empty when no set is active.
     */
    std::vector<tree::Command> repeatOptions() const
    {
        if (repeatStack.empty()) return {};
        const RepeatFrame& f = repeatStack.back();

        if (f.excludeAll) return {};

        std::vector<tree::Command> out;
        for (size_t i = 0; i < f.set.size(); ++i)
        {
            bool used = i < tree::MAX_TRACKED_SIBLINGS && (f.used & (uint64_t{1} << i));
            tree::Command child = f.set.at(i);

            if (used && !child.hasProp(tree::CommandNode::MULTI_USE)) continue;

            if (!used && f.used != 0 && !f.showAll
                && child.hasProp(tree::CommandNode::RECURSE_HIDE)) continue;

            if (!used && !f.excludedNames.empty())
            {
                bool excluded = false;
                for (std::string_view n : f.excludedNames)
                    if (n == child.name()) { excluded = true; break; }
                if (excluded) continue;
            }

            if (!used && f.included)
            {
                bool kept = false;
                for (std::string_view n : f.includedNames)
                    if (n == child.name()) { kept = true; break; }
                if (!kept) continue;
            }

            out.push_back(child);
        }
        return out;
    }

private:

    /**
     * @brief Tests a word against one keyword candidate by name.
     *
     * A placeholder's name (@ref isVolatile) is never compared as text — see the class description's note on why —
     * so it is reported as a PATTERN match unconditionally, leaving the real check to matchPattern().
     *
     * @param cmdName The candidate's keyword, or a placeholder's name.
     * @param raw     The word typed.
     * @return EXACT for a full case-insensitive match, PARTIAL for a prefix of one, PATTERN when @p cmdName is a
     *         placeholder, NONE otherwise.
     */
    static MatchState validateCommand(std::string_view cmdName, std::string_view raw)
    {
        if (isVolatile(cmdName))
            return MatchState::PATTERN;
        if (utils::lowerCmp(raw, cmdName))
            return MatchState::EXACT;
        else if (utils::partialLowerCmp(raw, cmdName))
            return MatchState::PARTIAL;
        return MatchState::NONE;
    }

    // MATCH PATTERN HELPERS

    /**
     * @brief Validates a WORD placeholder's value against the shape its preceding keyword implies.
     *
     * A bare WORD could mean almost anything, so the keyword just before it narrows what is accepted: "hostname"
     * takes a hostname-shaped string, "password" takes anything printable, "filename" takes a path, and so on. A
     * keyword not in the table falls back to a generic word pattern.
     *
     * @param input        The value typed.
     * @param previousMatch The keyword that preceded it, used to pick the pattern.
     * @return True when @p input matches the pattern for @p previousMatch, or the generic one if it names none.
     */
    static bool matchWord(std::string_view input, std::string_view previousMatch)
    {
        static const std::regex hostnameRx  { R"(^[A-Za-z0-9]([A-Za-z0-9\-\.]*[A-Za-z0-9])?$)" };
        static const std::regex nameRx      { R"(^[A-Za-z0-9\-]+$)" };
        static const std::regex passwordRx  { R"(^[ -~]+$)" };
        static const std::regex filenameRx  { R"(^[A-Za-z0-9_\-\.\/]+$)" };
        static const std::regex communityRx { R"(^[0-9]+:[0-9]+$)" };
        static const std::regex wordRx      { R"(^[A-Za-z0-9_\-\.\/]+$)" };

        static const std::unordered_map<std::string_view, const std::regex*> volatileWordMap {
            { "hostname", &hostnameRx }, { "name", &nameRx }, { "vrf", &nameRx }, { "route-map", &nameRx },
            { "policy-map", &nameRx }, { "group", &nameRx }, { "class", &nameRx }, { "pool", &nameRx },
            { "context", &nameRx }, { "vdpn-group", &nameRx },
            { "password", &passwordRx }, { "secret", &passwordRx }, { "key-string", &passwordRx },
            { "encryption type", &passwordRx },
            { "filename", &filenameRx }, { "flash", &filenameRx }, { "tftp", &filenameRx },
            { "dir", &filenameRx }, { "view", &filenameRx },
            { "community", &communityRx }, { "as number", &communityRx }
        };

        const std::regex* rx = &wordRx;
        auto it = volatileWordMap.find(previousMatch);
        if (it != volatileWordMap.end()) rx = it->second;

        return std::regex_match(input.begin(), input.end(), *rx);
    }
};
}

#endif // TRAVERSAL_CONTEXT_HPP
