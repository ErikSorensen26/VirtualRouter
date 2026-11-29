// Expression.cpp

#include "registry/show/interpret/Expression.h"

#include <cmath>

#include "registry/show/interpret/ExpressionValues.hpp"

namespace show
{
namespace
{
const Value NOTHING;

template <typename Op>
Value arithmetic(const Value& l, const Value& r, Op op)
{
    std::optional<double> x = numberOf(l), y = numberOf(r);
    if (!x || !y) return {};
    const double result = op(*x, *y);
    return std::isfinite(result) ? numericValue(result) : Value{};
}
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
    return root >= 0 && truthAt(root, ctx);
}

bool Expression::bindColumn(const ShowContext& ctx, uint32_t scope, size_t items, ShowContext::ColumnRef& out) const
{
    const Node& n = nodes[static_cast<size_t>(root)];
    return ctx.bindColumn(n.tok, n.handle, scope, items, out, n.arg == 0);
}

bool Expression::listRef(const ShowContext& ctx, ShowContext::ListRef& out) const
{
    const Node& n = nodes[static_cast<size_t>(root)];
    return ctx.listRef(n.tok, n.handle, out);
}

const Value* Expression::peekVariable(const ShowContext& ctx) const
{
    const Node& n = nodes[static_cast<size_t>(root)];
    return ctx.peek(n.tok, n.handle);
}

const Value* Expression::refAt(int at, const ShowContext& ctx, Value& tmp) const
{
    const Node& n = nodes[static_cast<size_t>(at)];
    if (n.kind == Kind::LIT) return &n.value;
    if (n.kind == Kind::VAR && n.arg == 0)
    {
        const Value* v = ctx.peek(n.tok, n.handle);
        return v ? v : &NOTHING;
    }
    tmp = eval(at, ctx);
    return &tmp;
}

int Expression::compareAt(int a, int b, const ShowContext& ctx) const
{
    Value lt, rt;
    const Value* l = refAt(a, ctx, lt);
    const Value* r = refAt(b, ctx, rt);

    // A literal's number was worked out when it was parsed.
    const Node& na = nodes[static_cast<size_t>(a)];
    const Node& nb = nodes[static_cast<size_t>(b)];
    const std::optional<double> x = na.kind == Kind::LIT ? na.litNumber : numberOf(*l);
    const std::optional<double> y = nb.kind == Kind::LIT ? nb.litNumber : numberOf(*r);
    if (x && y) return (*x > *y) - (*x < *y);
    return l->text.compare(r->text) < 0 ? -1 : (l->text == r->text ? 0 : 1);
}

bool Expression::truthAt(int at, const ShowContext& ctx) const
{
    const Node& n = nodes[static_cast<size_t>(at)];
    switch (n.kind)
    {
        case Kind::LIT: return truthy(n.value);
        case Kind::VAR:
            if (n.arg == 0)
            {
                // A flat list read whole is true when it has items, which needs none of them made into Values.
                if (const std::optional<bool> flat = ctx.peekFlatTruth(n.tok, n.handle)) return *flat;
                const Value* v = ctx.peek(n.tok, n.handle);
                return v && truthy(*v);
            }
            return truthy(eval(at, ctx));
        case Kind::NOT: return !truthAt(n.a, ctx);
        case Kind::OR: return truthAt(n.a, ctx) || truthAt(n.b, ctx);
        case Kind::AND: return truthAt(n.a, ctx) && truthAt(n.b, ctx);
        case Kind::COND: return truthAt(n.a, ctx) ? truthAt(n.b, ctx) : truthAt(n.c, ctx);
        case Kind::EQ: return compareAt(n.a, n.b, ctx) == 0;
        case Kind::NE: return compareAt(n.a, n.b, ctx) != 0;
        case Kind::LE: return compareAt(n.a, n.b, ctx) <= 0;
        case Kind::GE: return compareAt(n.a, n.b, ctx) >= 0;
        case Kind::LT: return compareAt(n.a, n.b, ctx) < 0;
        case Kind::GT: return compareAt(n.a, n.b, ctx) > 0;
        default: break;
    }
    return truthy(eval(at, ctx));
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
            else if (const Value* found = ctx.peek(n.tok, n.handle)) v = *found;
            return v;
        }
        case Kind::NOT: case Kind::OR: case Kind::AND: case Kind::EQ: case Kind::NE:
        case Kind::LE: case Kind::GE: case Kind::LT: case Kind::GT:
            return booleanValue(truthAt(at, ctx));
        case Kind::NEG:
        {
            const Value v = eval(n.a, ctx);
            std::optional<double> d = numberOf(v);
            return d ? numericValue(-*d) : Value{};
        }
        case Kind::SIZE:
        {
            const Value v = eval(n.a, ctx);
            return numericValue(static_cast<double>(v.isList ? v.items.size() : v.text.size()));
        }
        case Kind::COND: return truthAt(n.a, ctx) ? eval(n.b, ctx) : eval(n.c, ctx);
        default: return binaryAt(at, ctx);
    }
}

Value Expression::binaryAt(int at, const ShowContext& ctx) const
{
    const Node& n = nodes[static_cast<size_t>(at)];
    Value lt, rt;
    const Value& l = *refAt(n.a, ctx, lt);
    const Value& r = *refAt(n.b, ctx, rt);
    switch (n.kind)
    {
        case Kind::ADD:
        {
            std::optional<double> x = numberOf(l), y = numberOf(r);
            return (x && y) ? numericValue(*x + *y) : textValue(l.text + r.text);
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

        pieces.push_back(std::string(text.substr(pos, open - pos)));
        expressions.emplace_back(text.substr(open + 2, close - open - 2));
        pos = close + 1;
    }
    closing = std::string(text.substr(pos));
}

void TextTemplate::appendTo(std::string& out, const ShowContext& ctx) const
{
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        out += pieces[i];
        const Expression& ex = expressions[i];
        if (ex.variable())
        {
            if (const Value* v = ex.peekVariable(ctx)) out += v->text;
        }
        else
            out += ex.evaluate(ctx).text;
    }
    out += closing;
}
}
