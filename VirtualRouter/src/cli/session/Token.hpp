/**
 * @file Token.hpp
 * @brief A resolved CLI input token and its placeholder classification.
 * @ingroup CLI_RUNTIME
 */

#ifndef TOKEN_HPP
#define TOKEN_HPP

#include <cstdint>
#include <string_view>
#include "command/tree/nodes/Command.h"

namespace cli
{
namespace utils
{
    /// @brief Whether @p text is a numeric range placeholder such as `<0-255>`.
    bool isNumericRange(std::string_view);
}

/**
 * @brief Pattern category assigned to a token matched against a variable placeholder.
 * @ingroup CLI_RUNTIME
 *
 * Set on a @ref Token when the parser resolves a user-typed value against a
 * named placeholder in the command tree (e.g. `A.B.C.D`, `LINE`, `<0-255>`).
 * @ref P_NONE means the token is a fixed command keyword, not a user-supplied
 * value.
 */
enum Pattern : uint8_t
{
    P_WORD,          ///< Matches the `WORD` placeholder (hostname, name, identifier).
    P_LINE,          ///< Matches the `LINE` placeholder; value contains the full remainder of the input.
    P_HEX,           ///< Matches the 'Hex-String' placeholder; value must be hex.
    P_IPV4,          ///< Matches the `A.B.C.D` placeholder.
    P_IPV6,          ///< Matches the `X:X:X:X::X` placeholder.
    P_IPV6PFX,       ///< Matches the `X:X:X:X::X/<0-128>` placeholder.
    P_IPV4PFX,       ///< Matches the `A.B.C.D/nn` placeholder.
    P_MAC,           ///< Matches the `H.H.H` placeholder.
    P_NUMRNG,        ///< Matches a `<lo-hi>` numeric range placeholder.
    P_NONE,          ///< Fixed command keyword — not a user-supplied variable.
    P_COUNT,
};

/**
 * @brief Maps a placeholder string from the command tree to its @ref Pattern.
 *
 * Called during token resolution to classify whether a command-tree node is a
 * user-supplied variable placeholder (e.g. `"A.B.C.D"`, `"LINE"`, `"<0-255>"`)
 * or a fixed keyword. Returns @ref P_NONE for anything that does not match a
 * known placeholder.
 *
 * @param p  Placeholder string exactly as it appears in the command tree.
 * @return   The @ref Pattern that matches @p p, or @ref P_NONE.
 */
inline Pattern matchVolatilePattern(std::string_view p)
{
    if (p == "LINE")               return P_LINE;
    if (p == "WORD")               return P_WORD;
    if (p == "Hex-string")         return P_HEX;
    if (p == "A.B.C.D")            return P_IPV4;
    if (p == "X:X:X:X::X")         return P_IPV6;
    if (p == "X:X:X:X::X/<0-128>") return P_IPV6PFX;
    if (p == "A.B.C.D/nn")         return P_IPV4PFX;
    if (p == "H.H.H")              return P_MAC;
    if (utils::isNumericRange(p))  return P_NUMRNG;
    return P_NONE;
}

/**
 * @brief A single resolved token produced by @ref CliSession::parseInput.
 * @ingroup CLI_RUNTIME
 *
 * `value` is the exact lower-case tree name for a keyword token and the raw user input for a pattern token. `node`
 * is the tree node the word resolved to: for a pattern token the placeholder node, so the config binding is reachable
 * from the token carrying the argument. Words the parser could not resolve (unknown command, ambiguous prefix, the
 * synthesized end-of-command marker) carry @ref NO_NODE, so check @ref hasNode first. Only the index is kept, since
 * every token on a line resolves against the same tree.
 *
 * A LINE token holds the rest of the input in its `value`, so handlers receive the free-text argument as one string.
 */
struct Token
{
    /// @brief A word resolved to node @p n; the placeholder pattern, enum index and node index are read from it once.
    Token(std::string_view token, tree::Command& n)
        : value(token), node(n), pattern(matchVolatilePattern(n.name())),
          enumIdx(n.enumIdx()), nodeIdx(n.nodeIndex())
    {}

    /**
     * @brief A word no node resolved: an unknown command, an ambiguous prefix,
     * or the synthesized end-of-command marker. The cursor stays invalid, which
     * is what hasNode() and the flag accessors below test for.
     */
    explicit Token(std::string_view token)
        : value(token)
    {}

    std::string_view value;
    tree::Command node;
    Pattern pattern = P_NONE;
    uint32_t enumIdx;  ///< Copy of node.node().enumIdx(), or REGISTRY_EXT_NONE when @ref node carries no enum change.
    uint32_t nodeIdx;  ///< Copy of node.node().nodeIndex(); kept alongside @ref node for fast equality/ordering checks.
    uint32_t resolvedRegId = tree::CommandNode::REGISTRY_NONE; ///< Override regId for an ambiguous tuple write; see @ref effectiveRegId.
    bool deferredWrite = false; ///< Set by pairDeferredTokens() (ExecutorUtils.hpp) when this deferred token is paired with a resolver that itself binds no field, so this token's own write must still run.
    bool traverseAll = false;   ///< Set by mergeDeferredResolver() (ExecutorUtils.hpp) when the resolver paired with this deferred traversal carries `traverse_all`: a show covers every entry of the list, not only its default.

    /// @brief True when this token is the collapsed LINE argument (see the class doc).
    bool isLine()     const { return pattern == P_LINE; }

    /// @brief True when @ref node is valid and has a field bound to write into.
    bool hasNode()    const { return node.valid() && node.node().hasConfig(); }

    /// @brief True when @ref node is valid and triggers an action rather than (or in addition to) a config write.
    bool isAction()   const { return node.valid() && node.node().hasAction(); }

    /// @brief True when @ref node is valid and rescopes the rest of the line into a container, writing nothing itself.
    bool isTraverse() const { return node.valid() && node.node().hasTraverse(); }

    /// @brief True when @ref node is valid and renders a show format, writing nothing itself.
    bool isShow()     const { return node.valid() && node.node().hasShow(); }

    /// @brief True when @ref node is valid and enters a CLI mode with a bound field (see @ref modeFlagged for the unconditional flag).
    bool modeChange() const { return node.valid() && node.node().hasModeChange(); }

    /// @brief True when @ref node is valid and writes into one member of a tuple-typed field.
    bool tupChange()  const { return node.valid() && node.node().hasTuple(); }

    /// @brief True when @ref node is valid and its write should be deferred rather than applied immediately.
    bool deferred()   const { return node.valid() && node.node().hasDeferred(); }

    /// @brief True when @ref node is valid and needs a runtime resolver to pick its actual target field.
    bool resolver()   const { return node.valid() && node.node().hasResolver(); }

    /// @brief True when this token selected an enum value, keyed by @ref enumIdx rather than a parsed value.
    bool enumChange() const { return node.valid() && enumIdx != tree::CommandNode::REGISTRY_EXT_NONE; }

    /// @brief True when @ref node is valid and its tuple member assignment is ambiguous without @ref resolvedRegId.
    bool ambiguousTuple() const { return node.valid() && node.node().hasAmbiguousTuple(); }

    /// @brief regId to write into: the resolved override for an ambiguous tuple write, else the node's own.
    uint32_t effectiveRegId() const
    {
        return ambiguousTuple() ? resolvedRegId : node.node().regId;
    }

    /// @brief Tuple member index to write into.
    uint16_t effectiveTupleMember() const { return node.node().tupleMember(); }

    /// @brief An enum member that sets one bit of a bitmap field, not a value.
    bool bitMapFlag() const { return enumChange() && node.node().hasEnumBitMap(); }

    /**
     * @brief The REGISTRY_CHANGE flag, without requiring a bound field.
     *
     * Grouped like modeFlagged() and for the same reason: a rescope key (`ip dhcp pool LAN`) carries no config.
     */
    bool registryFlagged() const
    {
        return node.valid() && node.node().has(tree::CommandNode::REGISTRY_CHANGE);
    }

    /**
     * @brief The MODE_CHANGE flag alone, without requiring a bound field.
     *
     * Grouping asks this rather than modeChange(): a mode-entering line is one command and its key tokens carry no
     * config, so the group must claim them before any binding is resolved.
     */
    bool modeFlagged() const
    {
        return node.valid() && node.node().has(tree::CommandNode::MODE_CHANGE);
    }

    /**
     * @brief True for `exit` and `end`, which leave a mode rather than enter one.
     *
     * Unlike modeChange() it wants no bound field: an exit returns to whatever the navigation stack held.
     */
    bool modeExit() const { return node.valid() && node.node().hasModeExit(); }

    operator std::string_view() const { return value; }
};

inline bool operator==(const Token& t, std::string_view s) { return t.value == s; }
inline bool operator!=(const Token& t, std::string_view s) { return t.value != s; }
}

#endif // TOKEN_HPP
