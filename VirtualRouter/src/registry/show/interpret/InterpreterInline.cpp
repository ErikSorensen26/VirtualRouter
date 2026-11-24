// InterpreterInline.cpp
//
// Inline content: walked element by element while typed words are left to match, run from a compiled program otherwise.

#include "registry/show/interpret/Interpreter.h"

namespace show
{
formatter::Composition Interpreter::compose(const ElementPlan& p) const
{
    plans.ensure(p);
    formatter::Composition c;
    inlineInto(p, c.text);
    if (p.type == Element::Type::HANG)
        if (std::optional<uint32_t> h = attrs.number(p.indent)) c.hang = *h;
    return c;
}

void Interpreter::inlineInto(const ElementPlan& p, formatter::StyledText& text) const
{
    plans.ensure(p);
    if (p.type == Element::Type::TEXT)
    {
        interpolateInto(text, p);
        return;
    }

    // The line is padded out to a column; nothing is printed of its own.
    if (p.type == Element::Type::TAB)
    {
        text.padTo(attrs.number(p.col).value_or(0));
        return;
    }

    // With no typed word left to match, an element's content is the same text every time, so it is compiled once and run.
    if (!typed.pending())
        if (const InlineProgram* program = compiler.programFor(p))
        {
            run(*program, text);
            return;
        }

    walkInline(p, text);
}

void Interpreter::walkInline(const ElementPlan& p, formatter::StyledText& text) const
{
    const size_t from = text.text().size();

    text.append(p.open);
    switch (p.type)
    {
        case Element::Type::JOIN: joined(p, text); break;
        case Element::Type::PAD:
        case Element::Type::RJUST:
        case Element::Type::CENTER: fitted(p, text); break;
        case Element::Type::DURATION: durationInto(p, text); break;
        default: inlineBody(p, text); break;
    }
    if (recordLabels && !p.label.empty()) recordLabel(p, text, from);
    text.append(p.close);

    if (p.style) text.applyStyle(from, *p.style);
}

// The element's own text, without its brackets, is the value of its label.
void Interpreter::recordLabel(const ElementPlan& p, const formatter::StyledText& text, size_t from) const
{
    const std::string_view value = formatter::trimSpaces(std::string_view(text.text()).substr(from + p.open.size()));
    structure.entry(p.label, {}, value);
    ++labelsRecorded;
}

void Interpreter::inlineBody(const ElementPlan& p, formatter::StyledText& text) const
{
    plans.ensure(p);
    if (!typed.pending())
    {
        run(compiler.bodyProgramFor(p), text);
        return;
    }
    if (!p.ownText.empty())
    {
        interpolateInto(text, p);
        return;
    }

    for (const ElementPlan& c : plans.kidsOf(p))
        if (c.type != Element::Type::SKIP && visible(c)) inlineInto(c, text);
}

// The content once per item, with the separator between.
void Interpreter::joined(const ElementPlan& p, formatter::StyledText& text) const
{
    std::string held;
    std::string_view sep = p.sep.literal;
    if (p.sep.expr)
    {
        held = p.sep.expr->evaluate(values).text;
        sep = held;
    }
    bool first = true;
    each(p, [&] {
        if (!first) text.append(sep);
        first = false;
        inlineBody(p, text);
    });
}

// The content in a field of the given width, never cut.
void Interpreter::fitted(const ElementPlan& p, formatter::StyledText& text) const
{
    const ScratchPool::Lease lease(scratch);
    formatter::StyledText& body = lease.get();
    inlineBody(p, body);

    const size_t width = attrs.number(p.width).value_or(0);
    const size_t fill = body.width() < width ? width - body.width() : 0;

    size_t left = 0;
    if (p.type == Element::Type::RJUST) left = fill;
    else if (p.type == Element::Type::CENTER) left = fill / 2;

    text.append(left, ' ');
    text.append(body);
    text.append(fill - left, ' ');
}

void Interpreter::durationInto(const ElementPlan& p, formatter::StyledText& text) const
{
    const ScratchPool::Lease lease(scratch);
    formatter::StyledText& seconds = lease.get();
    inlineBody(p, seconds);

    const Attribute* style = p.node.attribute(Attr::STYLE);
    if (style && style->form == Form::KEYWORD) appendDuration(text.buffer(), seconds.text(), style->value);
    else text.append(seconds.text());
}

void Interpreter::interpolateInto(formatter::StyledText& text, const ElementPlan& p) const
{
    if (!p.tmpl) text.append(p.ownText);
    else p.tmpl->appendTo(text.buffer(), values);
}

void Interpreter::runOps(const InlineProgram& program, std::string& buffer, formatter::StyledText* text) const
{
    using Code = InlineOp::Code;
    size_t marks[InlineProgram::MAX_MARKS];
    size_t depth = 0;

    const std::vector<InlineOp>& ops = program.ops;
    for (size_t at = 0; at < ops.size();)
    {
        const InlineOp& op = ops[at++];
        switch (op.code)
        {
            case Code::LITERAL: buffer.append(op.text); break;
            case Code::READ:
                if (const Value* v = op.expr->peekVariable(values)) buffer.append(v->text);
                break;
            case Code::EVAL: buffer.append(op.expr->evaluate(values).text); break;
            case Code::JUMP_IF_NOT:
                if (!op.expr->holds(values)) at = op.target;
                break;
            case Code::JUMP_IF:
                if (op.expr->holds(values)) at = op.target;
                break;
            // Only a styled program has these, and only a styled text can take them.
            case Code::CHILD: if (text) inlineInto(*op.plan, *text); break;
            case Code::CHILD_IF_VISIBLE:
                if (text && visible(*op.plan)) inlineInto(*op.plan, *text);
                break;
            case Code::MARK: if (text) marks[depth++] = buffer.size(); break;
            case Code::STYLE: if (text) text->applyStyle(marks[--depth], op.style); break;
            case Code::DURATION:
            {
                const Value* v = op.expr->peekVariable(values);
                appendDuration(buffer, v ? std::string_view(v->text) : std::string_view(), op.target);
                break;
            }
        }
    }
}
}
