/**
 * @file CliEngine.h
 * @brief CLI engine: centralized command-tree, session, and configuration management.
 * @ingroup CLI_RUNTIME
 */

/**
 * @defgroup CLI Command Line Interface
 * @brief Command parsing, execution and the interactive session.
 */

/**
 * @defgroup CLI_RUNTIME CLI Runtime
 * @ingroup CLI
 * @brief Session management, engine, console, and configuration I/O.
 */

#ifndef CLI_ENGINE_H
#define CLI_ENGINE_H

#include <string>
#include <vector>
#include <memory>
#include "utils/text/Json.hpp"
#include <condition_variable>
#include <Mock.hpp>
#include "core/StartupFiles.hpp"
#include "command/tree/CommandTree.h"
#include "cli/terminal/ConsoleController.hpp"

#define COMMAND_BIN "./configs/Commands.bin"
#define COMMAND_TREE "../VirtualRouter/commands"
#define SHOW_FORMATS "../VirtualRouter/show/formats"

namespace core { class Global; }
namespace interface { class Interface; enum class InterfaceType : uint8_t; }
namespace config { class GlobalRegistry; }
namespace config::serializer { class CommandPathIndex; }

static std::string_view CARRIAGE_RETURN = "<cr>";
static constexpr std::string_view DO_EXEC_KEYWORD = "do-exec";

namespace cli
{
class CliSession;
class CommandProcessor;
class ConsoleController;
struct ModeConfig;

/**
 * @enum RoutingMode
 * @brief Identifies which routing-protocol domain a command applies to, for gating config under the right CLI subtree.
 */
enum class RoutingMode
{
    BGP,            ///< Border Gateway Protocol.
    EIGRP_CLASSIC,  ///< Enhanced Interior Gateway Routing Protocol - Classic.
    EIGRP_NAMED,    ///< Enhanced Interior Gateway Routing Protocol - Named.
    OSPF,           ///< Open Shortest Path First (link-state routing).
    RIP             ///< Routing Information Protocol (distance-vector).
};

/**
 * @class CliEngine
 * @brief Centralized command-tree manager and multi-session orchestration layer for the CLI subsystem.
 *
 * Owns the global command tree (compiled from grammar JSON into a binary
 * format and mmap'd at runtime), the lifecycle of every active `CliSession`,
 * and the integration points with the router's persistent configuration and
 * boot-up sequence (`StartupFiles`, `recoverState()`). Sessions reach the `Mode` subsystem through the tree
 * this engine loads, so it is the authoritative root of all CLI structural information.
 *
 * ## Ownership & Lifecycle
 * Owns the dynamically allocated `CliSession` objects, destroyed in
 * `clearSessions()` or the destructor -- every session created must be
 * tracked in `sessions` so neither path leaks one. Also owns a memory-mapped
 * `CommandTree`, compiled once from grammar sources and cached in
 * `Commands.bin`; its content hash is checked against the grammar source
 * hash, and a mismatch regenerates it automatically. The tree is immutable
 * and memory-mapped for the rest of the process's life, which is what lets
 * `getCommandTree()` and `getCommandPathIndex()` hand out bare references:
 * nothing after initialization ever invalidates them.
 *
 * ## Concurrency Model
 * Sessions may read the command tree concurrently once it is loaded; nothing
 * mutates it afterward. `recoverState()` runs sequentially during engine
 * initialization, before any session is active, so it needs no locking of
 * its own. `stateCondition` is reserved for future cross-subsystem
 * synchronization and is not yet exercised by anything in this class.
 */
class CliEngine
{
public:
    friend class Internal_CliTest;

    static std::string defaultMode; ///< Default operational mode for newly created sessions (typically user EXEC).

    size_t paginationCount = 20; ///< Maximum number of entries displayed before pagination is triggered.

    std::vector<CliSession*> sessions; ///< All active CLI sessions, owned by the engine.

    core::Global& global; ///< Reference to the system wide global instance.

    /**
     * @brief Constructs the engine, binding it to @p global and the command tree already loaded from @p stfs.
     *
     * Applies the hardware port counts read from `stfs.hwConfigFile` onto
     * @p tree, so port-range placeholders in the grammar expand to this
     * router's actual interface count.
     *
     * @param global Reference to the global router manager/root routing instance registry.
     * @param stfs   Startup file collection describing command tree, schema, and recovery files.
     * @param tree   Command tree to bind; its port counts are applied from @p stfs.
     */
    CliEngine(core::Global& global, const core::StartupFiles& stfs, tree::CommandTree& tree);

    /// @brief Deletes every session still in @ref sessions; `global` and the command tree outlive this call.
    ~CliEngine();

    // SESSION MANAGEMENT

    /**
     * @brief Creates a new CLI session using the engine's default console implementation.
     *
     * The returned session is owned by the engine and returned as a raw pointer. The caller
     * should not delete it; destruction occurs in the engine’s destructor or `clearSessions()`.
     *
     * @param debug When true, enables debug behavior inside the session.
     * @return Pointer to the newly created session.
     */
    CliSession* createSession(bool debug = false);

    /**
     * @brief Creates a new CLI session using an externally supplied console implementation.
     *
     * This allows embedding environments and automated test harnesses to supply their own
     * input/output backend (terminal emulator, socket, file pipe, etc.).
     *
     * Ownership of the session remains with the engine; ownership of the console remains
     * with the caller.
     *
     * @param console External console handler to attach to the CLI session.
     * @return Pointer to the newly created session.
     */
    CliSession* createSession(ConsoleController& console);

    /// Creates a session that never touches the process terminal (no raw mode, banner or screen clear); for API front ends.
    CliSession* createHeadlessSession(ConsoleController& console);

    /// Destroys one session created by this engine and forgets it; a null or unknown pointer is ignored.
    void destroySession(CliSession* session);

    /**
     * @brief Destroys all active CLI sessions and clears the internal registry.
     *
     * This is typically used during router shutdown, topology reload, or test cleanup.
     */
    void clearSessions();

    // ACCESSORS

    /**
     * @brief Returns the global command tree used by all CLI sessions.
     *
     * The tree is immutable after initialization, which is what lets this hand out a bare reference safely.
     *
     * @return The loaded command tree.
     */
    tree::CommandTree& getCommandTree() const { return commandTree; }

    /**
     * @brief The field-to-canonical-path index over @ref getCommandTree, for
     * actions that serialize live config back to CLI text (`show
     * running-config`, `write`).
     *
     * Built once, on first use, and kept for the engine's lifetime -- the
     * same "immutable after initialization" property that lets
     * @ref getCommandTree return a bare reference applies here too, so
     * nothing after the first call re-walks the tree.
     *
     * @return The index.
     */
    config::serializer::CommandPathIndex& getCommandPathIndex();

    // UTILITIES

    /**
     * @brief True when @p input is a whole decimal integer (optional leading `+`/`-`), used to tell numeric tokens from keywords while parsing.
     *
     * @param input Input string.
     * @return True if numeric, false otherwise.
     */
    bool isNumeric(const std::string& input);

    /**
     * @brief Overwrites the first `prefix.length()` characters of @p original with @p prefix, in place.
     *
     * A no-op (returns @p original unchanged) when @p prefix is longer than @p original.
     *
     * @param prefix   The characters to write over the start of @p original.
     * @param original The string to overwrite; also the return value.
     * @return @p original, after being overwritten.
     */
    std::string& maskInput(std::string_view prefix, std::string& original);

private:
    ConsoleController controller;


    /**
     * @brief Declared but not defined anywhere in CliEngine.cpp; calling this would fail to link.
     *
     * @param command       The command string to undo.
     * @param executionMode The mode in which the command should be interpreted.
     */
    void undoCommand(std::string& command, std::string executionMode);

public:
    /**
     * @brief Restores configuration from the startup config file.
     *
     * Drives the startup file's command lines through @ref ConfigLoader: a
     * non-interactive session is created whose executor is bound to the global
     * registry, and each line is executed sequentially through it.
     *
     * Runs before any interactive session exists, so sessions bind their
     * context to the already-loaded running-config. Strictly single-threaded
     * and intended only for initialization.
     */
    void recoverState();

private:
    tree::CommandTree& commandTree; ///< Loaded command tree describing the full CLI grammar.
    std::condition_variable stateCondition; ///< Condition variable reserved for future synchronization.
    std::unique_ptr<config::serializer::CommandPathIndex> pathIndex; ///< Built on first use by @ref getCommandPathIndex; heap-allocated to keep CommandPathIndex incomplete here.
};
}

#endif // CLI_ENGINE_H
