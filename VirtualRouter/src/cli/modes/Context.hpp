/**
 * @file Context.hpp
 * @brief Execution context for a CLI mode.
 *
 * Carries the minimum state shared by every mode: a reference to the owning
 * `CliSession`, the type-erased pointer to the mode's config registry, and
 * the negation flag set when the user prefixes a command with `no`.
 */

/**
 * @defgroup CLI_MODE_CONTEXTS CLI Mode Contexts
 * @ingroup CLI_MODES
 * @brief Per-mode execution context types for User Exec, Privileged, Global, Interface, and protocol modes.
 */

#ifndef CONTEXT_HPP
#define CONTEXT_HPP

#include <cstdint>

namespace cli { struct CliModeParserFlag {}; }

/// @brief Namespace enclosing all CLI subsystem types.
namespace cli
{
struct Token;
class CliSession;

/**
 * @brief Execution context for a CLI mode.
 * @ingroup CLI_MODE_CONTEXTS
 *
 * Carries the minimum state every mode needs: a reference to the owning
 * `CliSession`, the type-erased pointer to the mode's config registry, and
 * the flags that control whether the current command is a `no`-form
 * negation or a `default`-form reset.
 *
 * ## Architectural Role
 * Stored in `Executor`'s ping-pong buffer as a type-erased `Context*` so
 * that the `Executor` can operate without knowing which registry the
 * pointer actually refers to. Command dispatch recovers the concrete type
 * via the `executeThunk` stored alongside it.
 *
 * ## Lifecycle & Ownership
 * Owned exclusively by the `Executor` that created it; destroyed on the
 * next `changeMode` or when the session ends.
 *
 * @see Executor
 */
class Context
{
public:
    Context(CliSession& term)
        : terminal(term)
    {}
    Context(CliSession& term, void* cfg)
        : terminal(term), ctx(cfg)
    {}

    CliSession& terminal;    ///< Reference to the owning CLI session.
    void* ctx = nullptr; ///< Opaque pointer to the mode-specific config registry (for use in executeThunks).

    /**
     * @brief Which registry @ref ctx points at, as a `config::registryIdV`.
     *
     * The pointer is erased on the way in and recovered by casting it back to
     * whatever registry a command's configId names. Nothing in that round trip
     * checks the two agree, so a node bound to the wrong registry -- a grammar
     * typo, a stale Commands.bin -- reads a field at an offset that means
     * nothing in the object actually there.
     *
     * Kept beside the pointer rather than derived, because a void* is exactly
     * the thing that cannot say what it points to. `NO_REGISTRY` means untagged:
     * checks pass, for contexts built before this was threaded through.
     */
    uint16_t ctxRegistry = NO_REGISTRY;

    /// @brief An untagged context, which the registry check waves through.
    static constexpr uint16_t NO_REGISTRY = 0xFFFF;

    /**
     * @brief Points the context at a registry and records which one it is.
     *
     * The two always move together -- a pointer set without its tag is exactly
     * the untagged state the tag exists to remove -- so they are set together
     * rather than left to each call site to remember.
     */
    void rescope(void* cfg, uint16_t registry) noexcept
    {
        ctx = cfg;
        ctxRegistry = registry;
    }

    bool negate = false;     ///< True when the command was entered with a `no` prefix.
    bool defaulted = false;  ///< True when the command was entered with a `default` prefix.
};
}

#endif // CONTEXT_HPP
