// ShowExpression.cpp

#include "ShowExpression.h"

#include <charconv>
#include <cmath>
#include <optional>
#include <string>

#include "utils/TokenHash.hpp"

namespace show
{
namespace
{
std::optional<double> number(const Value& v)
{
    if (v.isList || v.text.empty()) return std::nullopt;

    double d = 0;
    const char* end = v.text.data() + v.text.size();
    auto [p, ec] = std::from_chars(v.text.data(), end, d);
    if (ec != std::errc() || p != end) return std::nullopt;
    return d;
}

bool truth(const Value& v)
{
    if (v.isList) return !v.items.empty();
    if (v.text.empty() || v.text == "false") return false;
    if (std::optional<double> d = number(v)) return *d != 0;
    return true;
}

Value text(std::string s)
{
    Value v;
    v.text = std::move(s);
    return v;
}

Value boolean(bool b)
{
    return text(b ? "true" : "false");
}

Value numeric(double d)
{
    if (std::isfinite(d) && d == std::trunc(d) && std::fabs(d) < 1e15)
        return text(std::to_string(static_cast<long long>(d)));

    char buf[32];
    auto [p, ec] = std::to_chars(buf, buf + sizeof(buf), d);
    return text(std::string(buf, p));
}

int compare(const Value& a, const Value& b)
{
    std::optional<double> x = number(a), y = number(b);
    if (x && y) return (*x > *y) - (*x < *y);
    return a.text.compare(b.text) < 0 ? -1 : (a.text == b.text ? 0 : 1);
}

template <typename Op>
Value arithmetic(const Value& l, const Value& r, Op op)
{
    std::optional<double> x = number(l), y = number(r);
    if (!x || !y) return {};
    const double result = op(*x, *y);
    return std::isfinite(result) ? numeric(result) : Value{};
}
}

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

        if (c == '(')
        {
            ++pos;
            int v = conditional();
            if (!accept(")")) return fail();
            return v;
        }

        if (c == '\'' || c == '"')
        {
            const size_t close = src.find(c, pos + 1);
            if (close == std::string_view::npos) return fail();
            const int n = add(Kind::LIT);
            e.nodes[static_cast<size_t>(n)].value = text(std::string(src.substr(pos + 1, close - pos - 1)));
            pos = close + 1;
            return n;
        }

        if ((c >= '0' && c <= '9') || c == '.')
        {
            double d = 0;
            auto [p, ec] = std::from_chars(src.data() + pos, src.data() + src.size(), d);
            if (ec != std::errc()) return fail();
            pos = static_cast<size_t>(p - src.data());
            const int n = add(Kind::LIT);
            e.nodes[static_cast<size_t>(n)].value = numeric(d);
            return n;
        }

        const std::string_view name = identifier();
        if (name.empty()) return fail();

        const int n = add(Kind::LIT);
        if (name == "true") e.nodes[static_cast<size_t>(n)].value = boolean(true);
        else if (name == "false") e.nodes[static_cast<size_t>(n)].value = boolean(false);
        else
        {
            e.nodes[static_cast<size_t>(n)].kind = Kind::VAR;
            e.nodes[static_cast<size_t>(n)].tok = utils::tokenHash(name);

            // `name(@N)`: the prop is called with the Nth typed value.
            skipSpace();
            if (pos < src.size() && src[pos] == '(')
            {
                ++pos;
                if (!accept("@")) return fail();
                int index = 0;
                const auto [end, error] = std::from_chars(src.data() + pos, src.data() + src.size(), index);
                if (error != std::errc() || index < 1) return fail();
                pos = static_cast<size_t>(end - src.data());
                if (!accept(")")) return fail();
                e.nodes[static_cast<size_t>(n)].arg = index;
            }
        }
        return n;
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

std::optional<uint32_t> Expression::variable() const
{
    if (root >= 0 && nodes[static_cast<size_t>(root)].kind == Kind::VAR && nodes[static_cast<size_t>(root)].arg == 0)
        return nodes[static_cast<size_t>(root)].tok;
    return std::nullopt;
}

std::optional<uint32_t> Expression::listName() const
{
    if (root >= 0 && nodes[static_cast<size_t>(root)].kind == Kind::VAR) return nodes[static_cast<size_t>(root)].tok;
    return std::nullopt;
}

Value Expression::evaluate(const ShowContext& ctx) const
{
    return root < 0 ? Value{} : eval(root, ctx);
}

bool Expression::holds(const ShowContext& ctx) const
{
    return truth(evaluate(ctx));
}

Value Expression::eval(int at, const ShowContext& ctx) const
{
    const Node& n = nodes[static_cast<size_t>(at)];
    switch (n.kind)
    {
        case Kind::LIT: return n.value;
        case Kind::VAR:
        {
            Value v;
            if (n.arg > 0) ctx.lookupCall(n.tok, n.arg, v);
            else ctx.lookup(n.tok, v);
            return v;
        }
        case Kind::NOT: return boolean(!truth(eval(n.a, ctx)));
        case Kind::NEG:
        {
            const Value v = eval(n.a, ctx);
            std::optional<double> d = number(v);
            return d ? numeric(-*d) : Value{};
        }
        case Kind::SIZE:
        {
            const Value v = eval(n.a, ctx);
            return numeric(static_cast<double>(v.isList ? v.items.size() : v.text.size()));
        }
        case Kind::OR:
        {
            if (truth(eval(n.a, ctx))) return boolean(true);
            return boolean(truth(eval(n.b, ctx)));
        }
        case Kind::AND:
        {
            if (!truth(eval(n.a, ctx))) return boolean(false);
            return boolean(truth(eval(n.b, ctx)));
        }
        case Kind::COND: return truth(eval(n.a, ctx)) ? eval(n.b, ctx) : eval(n.c, ctx);
        default: break;
    }

    const Value l = eval(n.a, ctx);
    const Value r = eval(n.b, ctx);
    switch (n.kind)
    {
        case Kind::EQ: return boolean(compare(l, r) == 0);
        case Kind::NE: return boolean(compare(l, r) != 0);
        case Kind::LE: return boolean(compare(l, r) <= 0);
        case Kind::GE: return boolean(compare(l, r) >= 0);
        case Kind::LT: return boolean(compare(l, r) < 0);
        case Kind::GT: return boolean(compare(l, r) > 0);
        case Kind::ADD:
        {
            std::optional<double> x = number(l), y = number(r);
            return (x && y) ? numeric(*x + *y) : text(l.text + r.text);
        }
        case Kind::SUB: return arithmetic(l, r, [](double x, double y) { return x - y; });
        case Kind::MUL: return arithmetic(l, r, [](double x, double y) { return x * y; });
        case Kind::DIV: return arithmetic(l, r, [](double x, double y) { return x / y; });
        case Kind::MOD: return arithmetic(l, r, [](double x, double y) { return std::fmod(x, y); });
        default: break;
    }
    return {};
}

// ${...} pieces of a text, found once; the literal text between them is kept as it was written.
TextTemplate::TextTemplate(std::string_view text)
{
    size_t pos = 0;
    while (pos < text.size())
    {
        const size_t open = text.find("${", pos);
        if (open == std::string_view::npos) break;

        const size_t close = text.find('}', open + 2);
        if (close == std::string_view::npos) break;

        pieces.push_back({ std::string(text.substr(pos, open - pos)), true });
        expressions.emplace_back(text.substr(open + 2, close - open - 2));
        pos = close + 1;
    }
    tail = std::string(text.substr(pos));
}

void TextTemplate::appendTo(std::string& out, const ShowContext& ctx) const
{
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        out += pieces[i].literal;
        const Expression& ex = expressions[i];
        if (const std::optional<uint32_t> name = ex.variable())
        {
            if (const Value* v = ctx.peek(*name)) out += v->text;
        }
        else
            out += ex.evaluate(ctx).text;
    }
    out += tail;
}

Value evaluate(std::string_view body, const ShowContext& ctx)
{
    return Expression(body).evaluate(ctx);
}

bool isConditional(std::string_view body, const ShowContext& ctx)
{
    return Expression(body).holds(ctx);
}
}
