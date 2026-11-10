/**
 * @file Context.hpp
 * @brief Execution context for a CLI mode.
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
 * Carries the owning `CliSession`, the type-erased pointer to the mode's config registry, and the flags saying
 * whether the current command is a `no` negation or a `default` reset. The pointer is erased on the way in and
 * cast back to whatever registry a command's regId names, so it travels with a tag (ctxRegistry): a node bound to
 * the wrong registry would otherwise read a field at an offset that means nothing in the object there.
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
    void* ctx = nullptr; ///< Opaque pointer to the mode-specific config registry.

    uint16_t ctxRegistry = NO_REGISTRY; ///< Registry id ctx points at; `NO_REGISTRY` means untagged.
    uint8_t pendingCtxField = NO_FIELD;

    static constexpr uint16_t NO_REGISTRY = 0xFFFF; ///< An untagged context, which the registry check waves through.

    static constexpr uint8_t NO_FIELD = 0xFF; ///< An untagged field context, which the pending field check waves through.

    /**
     * @brief Points the context at a registry and records which one it is.
     *
     * The pointer and its tag always move together, so a pointer is never left untagged by a call site that forgot.
     *
     * @param cfg      The registry to write to.
     * @param registry Its `config::registryIdV`.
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
