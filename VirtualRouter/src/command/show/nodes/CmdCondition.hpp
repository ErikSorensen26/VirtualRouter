// CmdCondition.hpp: the if-cmd / unless-cmd language over the command words typed after the show action's own.

#ifndef SHOW_CMD_CONDITION_HPP
#define SHOW_CMD_CONDITION_HPP

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace show::cmdcond
{
/**
 * @brief One condition, parsed once and then evaluated against any number of typed word lists.
 *
 * A condition is a boolean expression of paths:
 *
 *     or   := and { "||" and }
 *     and  := not { "&&" not }
 *     not  := "!" not | atom
 *     atom := "(" or ")" | path
 *     path := [ "^" ] { word } [ "$" ]
 *
 * A path is true when its words appear among the typed words in order, other words allowed between them.
 * "^" pins the path to the very first typed word and "$" to the very last, so "^all$" means `all` and nothing else
 * and "^$" means no word was typed at all. "^" or "$" alone is always true.
 */
class Condition
{
public:
    /// @brief Parses @p src; throws std::runtime_error naming the problem when the text is not a condition.
    explicit Condition(std::string_view src);

    /// @brief Whether the condition holds for the typed @p words, looking only at those from index @p from on.
    bool holds(std::span<const uint32_t> words, size_t from) const;

private:
    enum class Kind : uint8_t { OR, AND, NOT, PATH };

    struct Node
    {
        Kind kind;
        int a = -1;            ///< OR/AND: left; NOT: operand; PATH: first hash.
        int b = -1;            ///< OR/AND: right; PATH: hash count.
        bool start = false;
        bool end = false;
    };

    class Parser;

    bool eval(int at, std::span<const uint32_t> words, size_t from) const;

    std::vector<Node> nodes;
    std::vector<uint32_t> hashes;
    int root = -1;
};

/// @brief Throws std::runtime_error when @p src is not a well-formed condition.
void validate(std::string_view src);

/// @brief Whether @p src holds for the typed @p words, looking only at those from index @p from on; parses every call.
bool holds(std::string_view src, std::span<const uint32_t> words, size_t from);
}

#endif // SHOW_CMD_CONDITION_HPP
