/**
 * @file CmdCondition.h
 * @brief The if-cmd / unless-cmd language over the command words typed after the show action's own.
 * @ingroup COMMAND_SHOW_NODES
 */

#ifndef SHOW_CMD_CONDITION_HPP
#define SHOW_CMD_CONDITION_HPP

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

/**
 * @namespace show::cmdcond
 * @brief The condition language of the `if-cmd` and `unless-cmd` attributes of a show format.
 */
namespace show::cmdcond
{
/**
 * @brief One `if-cmd` or `unless-cmd` condition, parsed once and then evaluated against any number of typed word lists.
 * @ingroup COMMAND_SHOW_NODES
 *
 * A condition is a boolean expression of paths:
 *
 *     or   := and { "||" and }
 *     and  := not { "&&" not }
 *     not  := "!" not | atom
 *     atom := "(" or ")" | path
 *     path := [ "^" ] { word } [ "$" ]
 *
 * A word is made of letters, digits and the characters `_ - . :`. A path is true when its words appear among the
 * typed words in order, with other words allowed between them. "^" pins the path to the first typed word and "$" to
 * the last, so "^all$" means the single word `all` and nothing else, and "^$" means no word was typed at all. "^" or
 * "$" alone is always true. `!`, `&&` and `||` combine paths as in C, and parentheses group.
 *
 * The typed words are the ones after the show action's own, as token hashes; a path's words are hashed with the same
 * function, so the comparison is between hashes. Parsing happens once, in the constructor, into a flat list of nodes,
 * so evaluating a condition for every row of a table costs no parsing.
 *
 * A Condition is a plain value: copyable, and safe to read from several threads.
 */
class Condition
{
public:
    /**
     * @brief Parses a condition.
     *
     * @param src The condition text, such as "^neighbors$ || (detail && !brief)".
     *
     * @throws std::runtime_error When @p src is not a condition. The message names the problem and the position in
     *         the text where the parser stopped, such as "expected a command word at position 3", "missing ')' at
     *         position 9", "'^' must start a path at position 4" or "unexpected ')' at position 8".
     */
    explicit Condition(std::string_view src);

    /**
     * @brief Tells whether the condition holds for a list of typed words.
     *
     * Words before @p from are ignored, as are their positions: "^" means the word at @p from, not the first word
     * of @p words. The interpreter passes the first word that no enclosing `cmd` element has consumed, so a nested
     * condition sees only the words left over for it.
     *
     * @param words Token hashes of the command words typed after the show action's own, in typed order.
     * @param from  Index in @p words of the first word to consider; an index at or past the end means no words.
     * @return True when the condition holds.
     */
    bool holds(std::span<const uint32_t> words, size_t from) const;

private:
    /// What a parsed node does: combine the results of its operands (OR, AND, NOT) or test a path of words (PATH).
    enum class Kind : uint8_t { OR, AND, NOT, PATH };

    /**
     * @brief One node of the parsed condition.
     *
     * Nodes are stored in the order the parser created them, so an operand always sits at a lower index than the
     * node that uses it, and the root is the last node.
     */
    struct Node
    {
        Kind kind;
        int a = -1;         ///< OR/AND: index of the left operand. NOT: index of the operand. PATH: index in @c hashes of the first word.
        int b = -1;         ///< OR/AND: index of the right operand. PATH: number of words in the path.
        bool start = false; ///< PATH only: the path began with '^'.
        bool end = false;   ///< PATH only: the path ended with '$'.
    };

    /// The recursive-descent parser. It fills @c nodes, @c hashes and @c root of the Condition it is given.
    class Parser;

    /**
     * @brief Evaluates one node and everything below it.
     *
     * @param at    Index in @c nodes of the node to evaluate.
     * @param words Token hashes of the typed words.
     * @param from  Index in @p words of the first word to consider.
     * @return The node's truth value. OR and AND stop at the first operand that decides the result.
     */
    bool eval(int at, std::span<const uint32_t> words, size_t from) const;

    std::vector<Node> nodes;      ///< Every node of the parsed condition, operands before the nodes that use them.
    std::vector<uint32_t> hashes; ///< The words of every PATH node end to end; a path owns the run [a, a + b).
    int root = -1;                ///< Index in @c nodes of the whole condition.
};

/**
 * @brief Checks that a condition is well formed without keeping it.
 *
 * Used by the show compiler to reject a bad `if-cmd` or `unless-cmd` when the format is compiled, instead of when
 * a user runs the command.
 *
 * @param src The condition text.
 *
 * @throws std::runtime_error When @p src is not a condition; see Condition::Condition().
 */
void validate(std::string_view src);

/**
 * @brief Parses a condition and evaluates it once.
 *
 * Parses on every call, so use Condition directly to evaluate the same text more than once.
 *
 * @param src   The condition text.
 * @param words Token hashes of the typed command words, in typed order.
 * @param from  Index in @p words of the first word to consider.
 * @return True when the condition holds.
 *
 * @throws std::runtime_error When @p src is not a condition; see Condition::Condition().
 */
bool holds(std::string_view src, std::span<const uint32_t> words, size_t from);
}

#endif // SHOW_CMD_CONDITION_HPP
