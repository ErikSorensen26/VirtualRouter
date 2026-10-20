// ShowExpression.hpp: the ${...} language; the compiled format stores each expression as text, parsed once into an Expression and evaluated from that.

#ifndef SHOW_EXPRESSION_H
#define SHOW_EXPRESSION_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "ShowContext.hpp"

namespace show
{
/// @brief One parsed ${...} body; parse errors leave it empty, which evaluates to an empty value.
class Expression
{
public:
    Expression() = default;
    explicit Expression(std::string_view body);

    Value evaluate(const ShowContext& ctx) const;
    bool holds(const ShowContext& ctx) const;

    /// @brief The name read, when the whole expression is nothing but a name: its value can then be read in place.
    std::optional<uint32_t> variable() const;

private:
    class Parser;

    enum class Kind : uint8_t
    {
        LIT, VAR, NOT, NEG, SIZE, OR, AND, COND,
        EQ, NE, LE, GE, LT, GT, ADD, SUB, MUL, DIV, MOD
    };

    struct Node
    {
        Kind kind = Kind::LIT;
        int a = -1, b = -1, c = -1;
        uint32_t tok = 0;
        Value value;
    };

    Value eval(int at, const ShowContext& ctx) const;

    std::vector<Node> nodes;
    int root = -1;
};

/// @brief A text with ${...} pieces in it, split once; appendTo() writes it out against a context.
class TextTemplate
{
public:
    explicit TextTemplate(std::string_view text);

    void appendTo(std::string& out, const ShowContext& ctx) const;

private:
    struct Piece
    {
        std::string literal;
        bool expression;
    };

    std::vector<Piece> pieces;
    std::vector<Expression> expressions;
    std::string tail;
};

Value evaluate(std::string_view body, const ShowContext& ctx);

bool isConditional(std::string_view body, const ShowContext& ctx);
}

#endif // SHOW_EXPRESSION_H
