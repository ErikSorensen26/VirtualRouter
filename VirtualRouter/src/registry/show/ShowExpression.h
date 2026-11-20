/**
 * @file ShowExpression.h
 * @brief The ${...} expression language of show formats.
 * @ingroup SHOW
 */

#ifndef SHOW_EXPRESSION_H
#define SHOW_EXPRESSION_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "ShowContext.hpp"

namespace show
{
/**
 * @brief One parsed `${...}` body, ready to evaluate against any number of contexts.
 * @ingroup SHOW
 *
 * The language is C-like: names read props, `'text'`/`"text"` and numbers are literals, and `true`/`false` are booleans.
 * Operators, loosest first: `?:`, `||`, `&&`, `== !=`, `< <= > >=`, `+ -`, `* / %`, unary `! -`, and the postfix `.size`
 * (a list's length or a text's byte count). Arithmetic needs numeric operands, and `+` joins the text of two non-numbers.
 *
 * Parsing happens once, at construction. A syntax error does not throw: it leaves the expression empty, and an empty
 * expression evaluates to an empty value, so one bad expression blanks its own field instead of failing the whole show.
 */
class Expression
{
public:
    Expression() = default;

    /**
     * @brief Parses @p body.
     * @param body The text between `${` and `}`.
     */
    explicit Expression(std::string_view body);

    /**
     * @brief Evaluates the expression.
     *
     * @param ctx Supplies the props the expression names; a name it does not know reads as empty.
     * @return The resulting value; empty for an empty expression.
     */
    Value evaluate(const ShowContext& ctx) const;

    /**
     * @brief Evaluates the expression as a condition.
     *
     * @param ctx Supplies the props the expression names.
     * @return True for a non-empty list, or for text that is not empty, not "false" and not a number equal to zero.
     */
    bool holds(const ShowContext& ctx) const;

    /**
     * @brief Tells whether the whole expression is just one name.
     *
     * Lets the interpreter read such a value in place with ShowContext::peek() instead of copying it. A name called
     * with an argument, `networks(@1)`, is not read in place: the call has to be made.
     *
     * @return The name's token hash, or nullopt for any other expression.
     */
    std::optional<uint32_t> variable() const;

    /**
     * @brief The name a list is looked up by when the whole expression is a name, with or without an argument.
     *
     * `networks` and `networks(@1)` are both the list `networks`: the rows of either are found under that name.
     *
     * @return The name's token hash, or nullopt for any other expression.
     */
    std::optional<uint32_t> listName() const;

private:
    class Parser;

    /// @brief What a parsed node does: a literal, a name, or an operator over its operands.
    enum class Kind : uint8_t
    {
        LIT, VAR, NOT, NEG, SIZE, OR, AND, COND,
        EQ, NE, LE, GE, LT, GT, ADD, SUB, MUL, DIV, MOD
    };

    /// @brief One parsed node; the operands are indexes into @c nodes.
    struct Node
    {
        Kind kind = Kind::LIT;
        int a = -1, b = -1, c = -1;
        uint32_t tok = 0;
        int arg = 0; ///< For a VAR called as `name(@N)`: the N, from 1; 0 for a plain name.
        Value value;
    };

    Value eval(int at, const ShowContext& ctx) const;

    std::vector<Node> nodes;
    int root = -1;
};

/**
 * @brief A text with `${...}` pieces in it, split once so that rendering it again costs no parsing.
 * @ingroup SHOW
 *
 * Used for every text in a format that may interpolate, such as a column header or a line of prose.
 */
class TextTemplate
{
public:
    /**
     * @brief Splits @p text at its `${...}` pieces and parses each.
     * @param text The template; an unterminated `${` is kept as literal text.
     */
    explicit TextTemplate(std::string_view text);

    /**
     * @brief Writes the text with each piece replaced by its value.
     *
     * @param out Appended to, so a caller can build a line from several templates.
     * @param ctx Supplies the props the pieces name.
     */
    void appendTo(std::string& out, const ShowContext& ctx) const;

private:
    /// @brief A literal run and the ${...} body that follows it, kept in the same-index slot of @c expressions.
    struct Piece
    {
        std::string literal;
        bool expression; ///< @warning Always true in the current constructor and never read by appendTo(); dead data.
    };

    std::vector<Piece> pieces;
    std::vector<Expression> expressions;
    std::string tail;
};

/**
 * @brief Parses and evaluates @p body in one step, for a caller that evaluates it once.
 *
 * @param body The text between `${` and `}`.
 * @param ctx  Supplies the props the expression names.
 * @return The resulting value.
 */
Value evaluate(std::string_view body, const ShowContext& ctx);

/**
 * @brief Parses @p body and evaluates it as a condition (see Expression::holds()).
 *
 * @param body The text between `${` and `}`.
 * @param ctx  Supplies the props the expression names.
 * @return True when the value is true.
 */
bool isConditional(std::string_view body, const ShowContext& ctx);
}

#endif // SHOW_EXPRESSION_H
