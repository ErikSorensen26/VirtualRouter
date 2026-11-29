// InlineProgram.cpp

#include "registry/show/interpret/InlineProgram.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <optional>

#include "utils/TokenHash.hpp"
#include "utils/Time.h"

namespace show
{
namespace
{
InlineOp literalOp(std::string_view text)
{
    InlineOp op;
    op.code = InlineOp::Code::LITERAL;
    op.text = text;
    return op;
}

InlineOp expressionOp(InlineOp::Code code, const Expression* expr, uint32_t target = 0)
{
    InlineOp op;
    op.code = code;
    op.expr = expr;
    op.target = target;
    return op;
}

// Neighbouring literals are one append.
void appendLiteral(std::vector<InlineOp>& ops, std::string_view text)
{
    if (text.empty()) return;
    if (!ops.empty() && ops.back().code == InlineOp::Code::LITERAL && ops.back().text.data() + ops.back().text.size() == text.data())
    {
        ops.back().text = std::string_view(ops.back().text.data(), ops.back().text.size() + text.size());
        return;
    }
    ops.push_back(literalOp(text));
}

// The ops for text that may hold ${...}.
void compileText(const ElementPlan& p, std::vector<InlineOp>& ops)
{
    if (!p.tmpl)
    {
        appendLiteral(ops, p.ownText);
        return;
    }
    const TextTemplate& t = *p.tmpl;
    for (size_t i = 0; i < t.pieceCount(); ++i)
    {
        appendLiteral(ops, t.literal(i));
        const Expression& expr = t.expression(i);
        ops.push_back(expressionOp(expr.variable() ? InlineOp::Code::READ : InlineOp::Code::EVAL, &expr));
    }
    appendLiteral(ops, t.tail());
}

// A child handed back to the walker, which decides whether it shows.
void appendWalkedChild(const ElementPlan& c, std::vector<InlineOp>& ops)
{
    InlineOp op;
    op.code = InlineOp::Code::CHILD_IF_VISIBLE;
    op.plan = &c;
    ops.push_back(op);
}

// A duration whose body is just one name, in a style of the format's own, is one op and not a child to hand back.
std::optional<InlineOp> durationOp(const ElementPlan& c)
{
    if (c.type != Element::Type::DURATION || !c.label.empty() || c.style || !c.tmpl) return std::nullopt;
    const TextTemplate& t = *c.tmpl;
    if (t.pieceCount() != 1 || !t.literal(0).empty() || !t.tail().empty() || !t.expression(0).variable()) return std::nullopt;

    const Attribute* style = c.node.attribute(Attr::STYLE);
    if (!style || style->form != Form::KEYWORD) return std::nullopt;
    return expressionOp(InlineOp::Code::DURATION, &t.expression(0), style->value);
}

bool writesOnlyText(const InlineOp& op)
{
    return op.code != InlineOp::Code::CHILD && op.code != InlineOp::Code::CHILD_IF_VISIBLE &&
           op.code != InlineOp::Code::MARK && op.code != InlineOp::Code::STYLE;
}
}

void appendDuration(std::string& out, std::string_view value, uint32_t style)
{
    uint64_t seconds = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), seconds);
    if (error != std::errc() || end != value.data() + value.size())
    {
        out.append(value);
        return;
    }

    static const uint32_t hms = utils::tokenHash("hms"), uptime = utils::tokenHash("uptime"),
                          words = utils::tokenHash("long"), sparse = utils::tokenHash("sparse");
    const std::chrono::seconds length{static_cast<std::chrono::seconds::rep>(seconds)};
    if (style == hms) out.append(utils::time::durationClock(length));
    else if (style == uptime) out.append(utils::time::durationUptime(length));
    else if (style == words) out.append(utils::time::durationWords(length, false));
    else if (style == sparse) out.append(utils::time::durationWords(length, true));
    else out.append(value); // `short` has no spelling of its own yet: the seconds stand.
}

const InlineProgram* InlineCompiler::compile(const ElementPlan& p)
{
    if (!compilable(p)) return nullptr;
    auto program = std::make_unique<InlineProgram>();
    if (!compileInto(p, program->ops, 0)) return nullptr;
    program->plain = std::ranges::all_of(program->ops, writesOnlyText);
    programs.push_back(std::move(program));
    return programs.back().get();
}

const InlineProgram& InlineCompiler::compileBodyOnly(const ElementPlan& p)
{
    auto program = std::make_unique<InlineProgram>();
    compileBody(p, program->ops, 0);
    programs.push_back(std::move(program));
    return *programs.back();
}

bool InlineCompiler::compilable(const ElementPlan& p)
{
    plans.ensure(p);
    switch (p.type)
    {
        // These do work of their own that the walker does: a column, a loop, a field width, a clock.
        case Element::Type::TEXT:
        case Element::Type::TAB:
        case Element::Type::JOIN:
        case Element::Type::PAD:
        case Element::Type::RJUST:
        case Element::Type::CENTER:
        case Element::Type::DURATION: return false;
        default: break;
    }
    // A labelled element records its text as a field, which only the walker knows how to do.
    return p.label.empty();
}

bool InlineCompiler::compileInto(const ElementPlan& p, std::vector<InlineOp>& ops, size_t depth)
{
    plans.ensure(p);
    const bool styled = p.style.has_value();
    if (styled && depth >= InlineProgram::MAX_MARKS) return false;

    if (styled)
    {
        InlineOp mark;
        mark.code = InlineOp::Code::MARK;
        ops.push_back(mark);
    }
    if (!p.open.empty()) ops.push_back(literalOp(p.open));
    compileBody(p, ops, depth + (styled ? 1 : 0));
    if (!p.close.empty()) ops.push_back(literalOp(p.close));
    if (styled)
    {
        InlineOp style;
        style.code = InlineOp::Code::STYLE;
        style.style = *p.style;
        ops.push_back(style);
    }
    return true;
}

void InlineCompiler::compileBody(const ElementPlan& p, std::vector<InlineOp>& ops, size_t depth)
{
    plans.ensure(p);
    if (!p.ownText.empty())
    {
        compileText(p, ops);
        return;
    }
    for (const ElementPlan& c : plans.kidsOf(p))
        if (c.type != Element::Type::SKIP) compileChild(c, ops, depth);
}

void InlineCompiler::compileChild(const ElementPlan& c, std::vector<InlineOp>& ops, size_t depth)
{
    plans.ensure(c);

    // What the typed words decide stays with visible(); a child it cannot be sure of goes back to the walker.
    const bool decidable = c.ifCmd.empty() && c.unlessCmd.empty();
    const bool text = c.type == Element::Type::TEXT;
    const std::optional<InlineOp> duration = decidable ? durationOp(c) : std::nullopt;
    if (!decidable || !(text || duration || compilable(c)))
    {
        appendWalkedChild(c, ops);
        return;
    }

    // The element's own conditions jump over everything it adds.
    const size_t start = ops.size();
    std::vector<size_t> jumps;
    const auto jumpOn = [&](InlineOp::Code code, const Expression* expr) {
        if (!expr) return;
        jumps.push_back(ops.size());
        ops.push_back(expressionOp(code, expr));
    };
    jumpOn(InlineOp::Code::JUMP_IF_NOT, c.ifExpr);
    jumpOn(InlineOp::Code::JUMP_IF, c.unlessExpr);

    if (duration) ops.push_back(*duration);
    else if (text) compileText(c, ops);
    else if (!compileInto(c, ops, depth))
    {
        // Too deeply nested to mark: undo the conditions and let the walker take it.
        ops.resize(start);
        appendWalkedChild(c, ops);
        return;
    }

    for (const size_t at : jumps) ops[at].target = static_cast<uint32_t>(ops.size());
}
}
