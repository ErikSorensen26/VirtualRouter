/**
 * @file CliSession.h
 * @brief Per-user CLI session: command parsing, mode navigation, and execution dispatch.
 * @ingroup CLI_RUNTIME
 */

#ifndef CLI_SESSION_H
#define CLI_SESSION_H

#include <string>
#include <vector>
#include <cstddef>

#include "cli/terminal/Console.h"
#include "cli/session/Token.hpp"
#include "cli/modes/Mode.hpp"
#include "cli/modes/Context.hpp"
#include "command/tree/nodes/Command.h"
#include "command/tree/nodes/ModeEntry.h"
#include "cli/execution/Executor.hpp"
#include "TreeNavigator.hpp"

class Internal_CliTest;
class Internal_EigrpConfigTest;
class Internal_GeneratedCommandTest;
class Internal_ActionTest;
class Internal_GeneratedActionTest;

namespace core { class VirtualRouter; }
namespace interface { class Interface; }

namespace types { enum class AddressFamily : uint8_t; }
namespace show { class JsonBuilder; }
namespace routing { namespace eigrp { class Eigrp; class EigrpNamed; class EigrpInterface; } }
namespace services { namespace protocol { namespace dhcp { struct DhcpNetworkConfig; } } }

namespace cli
{
class CommandProcessor;
class CliEngine;
class ConfigLoader;


/**
 * @brief Represents a single interactive CLI user session.
 *
 * One `CliSession` exists per connected user. It owns the full pipeline from
 * raw terminal input to mode-specific command execution:
 * - Tokenizing and resolving user input against the compiled command tree
 * - Driving tab-completion and inline help (`?`)
 * - Tracking the active CLI mode and navigating the mode stack
 * - Dispatching resolved token lists to the active mode parser
 * - Paginating command output through the terminal
 *
 * ## Architectural Role
 * `CliSession` is the boundary between the terminal layer (@ref Console /
 * @ref ConsoleController) and the config registries. It holds no protocol or
 * routing state directly — parsing resolves a command to a tree node, and the
 * field applier bound to that node writes through @ref Context.
 *
 * The shared command tree and global engine state live in @ref CliEngine;
 * `CliSession` only holds per-user view state (current mode, working directory
 * pointer, prompt string, pagination list).
 *
 * ## Lifecycle & Ownership
 * Created by @ref CliEngine, one per user connection. Construction
 * immediately enters `UserExec` mode and initializes the terminal. There is
 * no explicit teardown sequence — destruction of the session is sufficient.
 */
class CliSession : public Console
{
public:
    friend class ::Internal_CliTest;
    friend class ::Internal_EigrpConfigTest;
    friend class ::Internal_GeneratedCommandTest;
    friend class ::Internal_ActionTest;
    friend class ::Internal_GeneratedActionTest;
    friend class CommandProcessor;
    friend class CliEngine;
    friend class ConfigLoader;

    /**
     * @brief Constructs a session and enters the initial UserExec mode.
     *
     * Registers the session with the engine's command tree, sets up the
     * console, and prints the initialization banner. The session is ready
     * to accept input immediately after construction.
     *
     * @param engine      The shared CLI engine (command tree, global state).
     * @param controller  Terminal controller for I/O.
     * @param enableDebug Enables debug-mode output; only meaningful in DEBUG builds.
     * @param interactive True for a user-facing terminal session; false for a
     *                    config-loading session, which skips terminal setup
     *                    (raw mode, screen clear, banner) but still binds its
     *                    context to the global registry.
     */
    CliSession(CliEngine& engine, ConsoleController& controller, bool enableDebug = false,
               bool interactive = true);

    CliSession(const CliSession&) = delete;
    CliSession& operator=(const CliSession&) = delete;
    CliSession(CliSession&&) = delete;
    CliSession& operator=(CliSession&&) = delete;

    show::JsonBuilder* showJson = nullptr; ///< When set, a show command renders its structure into this document instead of printing text.
    bool showUnavailable = false;          ///< Set by a show for a feature this router lacks, so an API front end can answer with a status instead of the printed text.

    /**
     * @brief Executes one command line as typed, without reading the terminal.
     *
     * @param line The command line.
     * @return False when the line was refused.
     */
    bool run(std::string line) { return executeCommand(line); }

    /**
     * @brief Prints the prompt and pre-fills any pending nextLine input.
     *
     * Called after each completed command (or help/tab response) to redisplay
     * the prompt. If a `nextLine` string is queued (e.g. from tab-completion),
     * it is injected into the input buffer so the user sees the partial command.
     */
    void handlePrompt();

    /**
     * @brief Reads one line of input and executes the resulting command.
     * @param input  Optional injected input (for testing); empty = real terminal.
     * @return true if the command executed successfully.
     */
    bool handleInput(std::string input = "");


    // MODE MANAGEMENT (forwards to the navigation stack; called by command handlers)

    /// @brief Enters a sub-mode, pushing the current one so `popMode` can return here.
    template <typename S>
    requires config::IsConfigRegistryWrapper<S>
    bool changeMode(CliMode mode, S& configs) { return nav.changeMode(mode, configs); }

    /// @brief Jumps to a fixed mode and clears the nav stack (`end`, Ctrl-Z).
    template <typename S>
    requires config::IsConfigRegistryWrapper<S>
    bool resetAndChangeMode(CliMode mode, S& configs) { return nav.resetAndChangeMode(mode, configs); }

    /// @brief Returns to the previous mode; false if already at the bottom.
    bool popMode() { return nav.popMode(); }

    // PUBLIC STATE (read by command handlers after execution)

    /// @brief A `| include|exclude|begin <regex>` suffix the line being run carried; the suffix is cut off the line before it is parsed.
    struct OutputFilter
    {
        enum class Mode { NONE, INCLUDE, EXCLUDE, BEGIN };
        Mode mode = Mode::NONE;
        std::string pattern;
    };

    OutputFilter outputFilter;              ///< The line being run's output filter; Mode::NONE when it has none.
    std::vector<std::string> typedWords;    ///< The words of the line being run, minus any output filter.

    bool  showNamedArgument  = false; ///< Set by a show whose line carried a two-word value (an interface, a prefix).
    bool  textLine           = false; ///< Set when the last command contained a LINE-pattern token.
    bool  isModeChanged      = false; ///< Set when the last command caused a mode transition.

#ifdef DEBUG
    bool  isDebugModeEnabled = false;
#endif

    CliEngine& engine;

private:
    int runDepth = 0; ///< How many executeCommand calls are active; a `do` re-enters it.

    /// @brief Outcome of one @ref parseInput call, carrying everything @ref executeCommand needs.
    struct ParseResult
    {
        /// @brief What parseInput decided should happen to the line.
        enum class Status
        {
            EMPTY,      ///< Nothing to process (blank input).
            OK_,        ///< Fully resolved — execute resolvedCommand.
            HELP,       ///< Display helpList and re-prompt with nextLine.
            TAB,        ///< Autocomplete: re-prompt with nextLine.
            INVALID,    ///< Bad token — print caret at markerCommand position.
            AMBIGUOUS,  ///< Ambiguous token — print message.
            INCOMPLETE, ///< Valid prefix but command not finished.
            GLOBAL_CMD, ///< Standalone ? or vk_tab — already handled.
            DO_COMMAND, ///< "do <rest>" — re-execute in privileged mode.
        };

        Status status = Status::EMPTY;

        // Ok path
        std::vector<Token> tokens;

        /**
         * @brief Index of the first token matched against a pattern node rather than a
         * command name -- where the command's argument begins. NO_VALUE when the
         * command is all names, like a bool toggle.
         *
         * Indexes @ref tokens, which still carries any leading "no"/"default".
         * Read it through @ref valueTokens rather than against a sliced span.
         */
        size_t valueStart = tree::CommandTree::NPOS;

        /**
         * @brief The command's argument tokens, empty when it takes none.
         *
         * valueStart and tokens are both counted from the raw input, including
         * any negate/default prefix, so the slice is taken here where the two
         * agree. Callers working from a span that already dropped the prefix
         * would otherwise have to subtract it back out.
         */
        std::span<Token> valueTokens()
        {
            if (valueStart == tree::CommandTree::NPOS || valueStart >= tokens.size())
                return {};
            return std::span<Token>(tokens).subspan(valueStart);
        }

        // Help / Tab path
        std::vector<tree::Command> helpList;
        std::string      nextLine;

        // Invalid path
        std::string markerCommand; ///< Accumulated command text before the ^ marker.

        // Ambiguous path
        std::string ambiguousToken;

        // GlobalCmd path
        std::string globalToken;

        // DoCommand path
        std::string doRemainder;
    };

    // PARSING

    /**
     * @brief Parses `rawInput` against the current command tree.
     *
     * @param rawInput The line as typed; may be rewritten in place (e.g. by tab completion).
     * @return What to do with the line, plus everything @ref executeCommand needs to do it.
     */
    ParseResult parseInput(std::string& rawInput);

    /**
     * @brief Normalises, parses, and executes one command string.
     *
     * @param command The line as typed.
     * @param quiet   Suppresses the invalid-input marker. Set by the @ref tryGlobalCommand retry, an internal probe:
     *                the line is only invalid once both modes have refused it.
     * @return True if the command executed.
     */
    bool executeCommand(std::string& command, bool quiet = false);

    // SPECIAL COMMAND FLOWS

    /**
     * @brief Executes `remainder` in privileged mode for `do`, then restores the previous mode.
     *
     * @param remainder The command text after `do`.
     * @return True if the command executed.
     */
    bool tryDoCommand(const std::string& remainder);

    /**
     * @brief Re-attempts a failed command in GlobalConfiguration, then restores the previous mode.
     *
     * @param rawInput The line that failed in the current mode.
     * @return True if GlobalConfiguration accepted it.
     */
    bool tryGlobalCommand(const std::string& rawInput);

    // MODE MANAGEMENT

    /// @brief Returns the CLI mode for the navigation stack's current entry.
    CliMode getMode();

    // DISPLAY

    /**
     * @brief Begins paginating @p list, printing as many entries fit before the first page break.
     *
     * Takes ownership of @p list into @ref paginationList; @ref handlePagination
     * advances through the remainder on each subsequent keypress.
     */
    void displayCommands(std::vector<tree::Command>& list);

    /**
     * @brief Prints the next page of @ref paginationList, or ends pagination.
     *
     * Called with `'\0'` right after @ref displayCommands queues the list (no
     * key pressed yet, nothing to print), and again on each subsequent
     * keypress to advance; space pages forward, any other key ends it.
     *
     * @param ch Key that triggered the call, or '\0' for the initial call.
     */
    bool handlePagination(char ch = '\0');

    Context context; ///< Carries the active mode's config pointer.

    // CONFIG-TREE TRACKING

    tree::Command prevConfig; ///< Command-tree root before the last tryGlobalCommand detour.
    tree::CommandTree& commandTree; ///< The engine's compiled command tree.
    TreeNavigator nav;

    // EXECUTION

    execution::Executor executor;

    // PAGINATION

    std::vector<tree::Command> paginationList; ///< Remaining commands to display; non-empty while paging.
    size_t  maxNameLength = 0; ///< Widest name in paginationList, used to align descriptions.
    void*   previousMode = nullptr; ///< Pointer to the previous config object.

    std::vector<std::string> executionHistory; ///< Resolved command strings for commands that mutate list-type config.

};
} // namespace cli

#endif // CLI_SESSION_H
