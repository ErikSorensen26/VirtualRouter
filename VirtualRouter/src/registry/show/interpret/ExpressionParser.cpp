// ExpressionParser.cpp

#include "registry/show/interpret/Expression.h"

#include <cctype>
#include <charconv>
#include <string>

#include "registry/show/interpret/ExpressionValues.hpp"
#include "utils/TokenHash.hpp"

namespace show
{
// Parses once into a flat tree; evaluating walks it and never looks at the text again.
class Expression::Parser
{
public:
    Parser(std::string_view src, Expression& out) : src(src), e(out) {}

    void run()
    {
        e.root = conditional();
        skipSpace();
        if (failed || pos != src.size())
        {
            e.nodes.clear();
            e.root = -1;
        }
    }

private:
    using Kind = Expression::Kind;

    int add(Kind kind, int a = -1, int b = -1, int c = -1)
    {
        Node n;
        n.kind = kind;
        n.a = a;
        n.b = b;
        n.c = c;
        e.nodes.push_back(std::move(n));
        return static_cast<int>(e.nodes.size()) - 1;
    }

    // Makes node n a literal holding v, with the number v spells kept beside it when it is one.
    void setLiteral(int n, Value v)
    {
        Node& node = e.nodes[static_cast<size_t>(n)];
        node.value = std::move(v);
        node.litNumber = numberOf(node.value);
    }

    int conditional()
    {
        int c = logicalOr();
        if (!accept("?")) return c;

        int a = conditional();
        if (!accept(":")) return fail();
        int b = conditional();
        return add(Kind::COND, c, a, b);
    }

    int logicalOr()
    {
        int l = logicalAnd();
        while (accept("||")) l = add(Kind::OR, l, logicalAnd());
        return l;
    }

    int logicalAnd()
    {
        int l = equality();
        while (accept("&&")) l = add(Kind::AND, l, equality());
        return l;
    }

    int equality()
    {
        int l = relational();
        while (true)
        {
            if (accept("==")) l = add(Kind::EQ, l, relational());
            else if (accept("!=")) l = add(Kind::NE, l, relational());
            else return l;
        }
    }

    int relational()
    {
        int l = additive();
        while (true)
        {
            if (accept("<=")) l = add(Kind::LE, l, additive());
            else if (accept(">=")) l = add(Kind::GE, l, additive());
            else if (accept("<")) l = add(Kind::LT, l, additive());
            else if (accept(">")) l = add(Kind::GT, l, additive());
            else return l;
        }
    }

    int additive()
    {
        int l = multiplicative();
        while (true)
        {
            if (accept("+")) l = add(Kind::ADD, l, multiplicative());
            else if (accept("-")) l = add(Kind::SUB, l, multiplicative());
            else return l;
        }
    }

    int multiplicative()
    {
        int l = unary();
        while (true)
        {
            if (accept("*")) l = add(Kind::MUL, l, unary());
            else if (accept("/")) l = add(Kind::DIV, l, unary());
            else if (accept("%")) l = add(Kind::MOD, l, unary());
            else return l;
        }
    }

    int unary()
    {
        if (accept("!")) return add(Kind::NOT, unary());
        if (accept("-")) return add(Kind::NEG, unary());
        return postfix();
    }

    int postfix()
    {
        int v = primary();
        while (accept("."))
        {
            const std::string_view member = identifier();
            if (member != "size") return fail();
            v = add(Kind::SIZE, v);
        }
        return v;
    }

    int primary()
    {
        skipSpace();
        if (pos >= src.size()) return fail();

        const char c = src[pos];
        if (c == '(') return group();
        if (c == '\'' || c == '"') return quoted(c);
        if ((c >= '0' && c <= '9') || c == '.') return numberLiteral();
        return word();
    }

    int group()
    {
        ++pos;
        int v = conditional();
        if (!accept(")")) return fail();
        return v;
    }

    int quoted(char quote)
    {
        const size_t close = src.find(quote, pos + 1);
        if (close == std::string_view::npos) return fail();
        const int n = add(Kind::LIT);
        setLiteral(n, textValue(std::string(src.substr(pos + 1, close - pos - 1))));
        pos = close + 1;
        return n;
    }

    int numberLiteral()
    {
        double d = 0;
        auto [p, ec] = std::from_chars(src.data() + pos, src.data() + src.size(), d);
        if (ec != std::errc()) return fail();
        pos = static_cast<size_t>(p - src.data());
        const int n = add(Kind::LIT);
        setLiteral(n, numericValue(d));
        return n;
    }

    // `true`, `false`, or the name of a prop.
    int word()
    {
        const std::string_view name = identifier();
        if (name.empty()) return fail();

        const int n = add(Kind::LIT);
        if (name == "true") e.nodes[static_cast<size_t>(n)].value = booleanValue(true);
        else if (name == "false") e.nodes[static_cast<size_t>(n)].value = booleanValue(false);
        else
        {
            e.nodes[static_cast<size_t>(n)].kind = Kind::VAR;
            e.nodes[static_cast<size_t>(n)].tok = utils::tokenHash(name);
            if (!callArgument(n)) return fail();
        }
        return n;
    }

    // Reads the `(@N)` that may follow a name, which calls the prop with the Nth typed value; false when it is malformed.
    bool callArgument(int n)
    {
        skipSpace();
        if (pos >= src.size() || src[pos] != '(') return true;
        ++pos;
        if (!accept("@")) return false;
        int index = 0;
        const auto [end, error] = std::from_chars(src.data() + pos, src.data() + src.size(), index);
        if (error != std::errc() || index < 1) return false;
        pos = static_cast<size_t>(end - src.data());
        if (!accept(")")) return false;
        e.nodes[static_cast<size_t>(n)].arg = index;
        return true;
    }

    std::string_view identifier()
    {
        skipSpace();
        const size_t start = pos;
        while (pos < src.size() && (std::isalnum(static_cast<unsigned char>(src[pos])) || src[pos] == '_'))
            ++pos;
        return src.substr(start, pos - start);
    }

    bool accept(std::string_view op)
    {
        skipSpace();
        if (src.substr(pos, op.size()) != op) return false;
        pos += op.size();
        return true;
    }

    void skipSpace()
    {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n')) ++pos;
    }

    int fail()
    {
        failed = true;
        return -1;
    }

    std::string_view src;
    Expression& e;
    size_t pos = 0;
    bool failed = false;
};

Expression::Expression(std::string_view body)
{
    Parser(body, *this).run();
}
}
