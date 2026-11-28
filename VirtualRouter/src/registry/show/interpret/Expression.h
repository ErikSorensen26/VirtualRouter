/**
 * @file Expression.h
 * @brief The ${...} expression language of show formats.
 * @ingroup SHOW
 */

#ifndef SHOW_EXPRESSION_H
#define SHOW_EXPRESSION_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "registry/show/data/Context.hpp"

namespace show
{
/**
 * @brief One parsed `${...}` body, ready to evaluate against any number of contexts.
 * @ingroup SHOW
 *
 * The language is C-like: names read props, `'text'`/`"text"` and numbers are literals, and `true`/`false` are booleans.
 * Operators, loosest first: `?:`, `||`, `&&`, `== !=`, `< <= > >=`, `+ -`, `* / %`, unary `! -`, and the postfix `.size`
 * (a list's length or a text's byte count). Arithmetic needs numeric operands, except that `+` joins the two texts unless both are numbers.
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

    /**
     * @brief Reads the one name the expression is made of, in place and without a copy.
     *
     * Only for an expression whose variable() is set. The answer is remembered inside the expression, so reading
     * the same name for every row costs a pointer check rather than a lookup.
     *
     * @param ctx Supplies the prop.
     * @return The value, or null when the context declares no such name. Valid until the next enter() or leave().
     */
    const Value* peekVariable(const ShowContext& ctx) const;

    /// @brief ShowContext::bindColumn() for the one name the expression is made of; only for an expression whose variable() is set.
    bool bindColumn(const ShowContext& ctx, uint32_t scope, size_t items, ShowContext::ColumnRef& out) const;

    /// @brief ShowContext::listRef() for the one name the expression is made of; only for an expression whose variable() is set.
    bool listRef(const ShowContext& ctx, ShowContext::ListRef& out) const;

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
        std::optional<double> litNumber; ///< The number a LIT's text spells, parsed once.
        mutable ShowContext::Handle handle; ///< For a plain VAR: where the context kept the name last time.
    };

    Value eval(int at, const ShowContext& ctx) const;

    /// @brief Evaluates an arithmetic node over its two operands.
    Value binaryAt(int at, const ShowContext& ctx) const;

    /// @brief The truth of node @p at, read without copying any value a name holds.
    bool truthAt(int at, const ShowContext& ctx) const;

    /// @brief Node @p at as a value in place when it is a literal or a plain name, else evaluated into @p tmp.
    const Value* refAt(int at, const ShowContext& ctx, Value& tmp) const;

    /// @brief Orders two operands, numerically when both read as numbers.
    int compareAt(int a, int b, const ShowContext& ctx) const;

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

    /// @brief How many `${...}` pieces the text has; piece i is literal(i) followed by expression(i), and tail() follows the last.
    size_t pieceCount() const { return pieces.size(); }

    /// @brief The literal text before piece @p i.
    std::string_view literal(size_t i) const { return pieces[i]; }

    /// @brief The expression of piece @p i.
    const Expression& expression(size_t i) const { return expressions[i]; }

    /// @brief The literal text after the last piece.
    std::string_view tail() const { return closing; }

private:
    std::vector<std::string> pieces; ///< The literal text before each `${...}`; the expression of the same index follows it.
    std::vector<Expression> expressions;
    std::string closing;
};
}

#endif // SHOW_EXPRESSION_H
