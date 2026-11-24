// Interpreter.cpp
//
// The walk itself: which elements show, `cmd` matching against the typed words, and loops over lists.

#include "registry/show/interpret/Interpreter.h"

#include "registry/show/format/Legend.h"
#include "registry/show/format/LineBuilder.h"
#include "registry/show/format/Output.h"
#include "registry/show/format/Table.h"

namespace show
{
void Interpreter::render(Node root, std::span<const uint32_t> typedHashes)
{
    if (!root) return;
    typed = TypedWords{typedHashes};

    // A table reads the props of a list of children from each child as it writes the row, so nothing is fetched ahead of it,
    // and the lists the props were read from are let go as soon as the render is done.
    values.streamRows(true);
    const ElementPlan& plan = plans.planOf(root);
    settle(plan);
    node(plan);
    values.releaseProviders();
}

void Interpreter::children(const ElementPlan& p)
{
    for (const ElementPlan& c : plans.kidsOf(p)) node(c);
}

void Interpreter::node(const ElementPlan& p)
{
    if (!visible(p)) return;

    // A matching cmd consumes its words; what is left selects among its descendants, and the words come back after.
    const TypedWords before = typed;
    if (p.hasCmd)
        if (const size_t len = matchLength(p))
        {
            typed.consume(len);
            settle(p);
        }

    switch (p.type)
    {
        case Element::Type::SECTION: section(p); break;
        case Element::Type::INDENT: indented(p); break;
        case Element::Type::LINE: textLine(p, false); break;
        case Element::Type::PROSE: textLine(p, true); break;
        case Element::Type::BLANK: out.blank(attrs.number(p.node, Attr::COUNT).value_or(1)); break;
        case Element::Type::SEP: separator(p); break;
        case Element::Type::RAW: rawText(p); break;
        case Element::Type::KV: kv(p); break;
        case Element::Type::LEGEND: legend(p); break;
        case Element::Type::TABLE: table(p); break;
        case Element::Type::REPEAT: repeat(p); break;
        case Element::Type::LIST: list(p); break;
        default: children(p); break;
    }
    typed = before;
}

bool Interpreter::visible(const ElementPlan& p) const
{
    plans.ensure(p);
    if (p.unconditional && (!typed.pending() || !p.selectable)) return true;
    if (!conditionsHold(p)) return false;

    // With words left to match, only the elements on the way to a matching cmd show.
    if (!typed.pending() || !p.selectable) return true;
    if (p.hasCmd) return matchLength(p) != 0;
    return leadsTo(p);
}

bool Interpreter::conditionsHold(const ElementPlan& p) const
{
    if (p.ifExpr && !p.ifExpr->holds(values)) return false;
    if (p.unlessExpr && p.unlessExpr->holds(values)) return false;

    if (!p.ifCmd.empty())
    {
        if (!p.ifCmdCond) p.ifCmdCond = &plans.condition(p.ifCmd);
        if (!typed.satisfies(*p.ifCmdCond)) return false;
    }
    if (!p.unlessCmd.empty())
    {
        if (!p.unlessCmdCond) p.unlessCmdCond = &plans.condition(p.unlessCmd);
        if (typed.satisfies(*p.unlessCmdCond)) return false;
    }
    return true;
}

size_t Interpreter::matchLength(const ElementPlan& p) const
{
    plans.ensureCmd(p);
    return typed.match(p.cmdWords);
}

bool Interpreter::leadsTo(const ElementPlan& p) const
{
    for (const ElementPlan& c : plans.kidsOf(p))
    {
        if (!c.selectable) continue;
        if (c.hasCmd ? matchLength(c) != 0 : leadsTo(c)) return true;
    }
    return false;
}

void Interpreter::settle(const ElementPlan& p)
{
    while (typed.pending() && !leadsTo(p)) typed.skip();
}

bool Interpreter::skipped(const ElementPlan& p) const
{
    if (!plans.hasSkip(p)) return false;
    for (const ElementPlan& c : plans.kidsOf(p))
        if (c.type == Element::Type::SKIP && visible(c)) return true;
    return false;
}

const Value* Interpreter::listOf(const ElementPlan& p, Value& held, Value& wrapped) const
{
    plans.ensureIn(p);
    if (!p.inExpr) return nullptr;

    const Value* list = nullptr;
    if (p.inVar) list = p.inExpr->peekVariable(values);
    else
    {
        held = p.inExpr->evaluate(values);
        list = &held;
    }
    if (!list || list->isList) return list;

    // A singular result with text is a list of one, so an element written for a single value still iterates once.
    if (list->text.empty()) return nullptr;
    wrapped.isList = true;
    wrapped.items.push_back(*list);
    return &wrapped;
}
}
