// InterpreterBlocks.cpp
//
// The block elements other than tables.

#include "registry/show/interpret/Interpreter.h"

#include "registry/show/interpret/ElementSpecs.h"
#include "registry/show/format/Legend.h"
#include "registry/show/format/LineBuilder.h"
#include "registry/show/format/Output.h"
#include "registry/show/format/Table.h"

namespace show
{
void Interpreter::indented(const ElementPlan& p)
{
    const size_t saved = out.indentPush(attrs.number(p.node, Attr::INDENT).value_or(2), attrs.flag(p.node, Attr::ABS));
    children(p);
    out.indentPop(saved);
}

void Interpreter::textLine(const ElementPlan& p, bool prose)
{
    // A labelled element inside the line is a field of its own; only a line with none is recorded as free text.
    recordLabels = structure.active();
    labelsRecorded = 0;
    formatter::Composition c = compose(p);
    recordLabels = false;
    if (labelsRecorded == 0)
    {
        // A line that opens with "% " is the router refusing, not output: an API client reads it as an error.
        const std::string_view said = c.text.text();
        if (said.starts_with("% ")) structure.entry("error", {}, said.substr(2));
        else structure.line(said);
    }
    if (prose) out.prose(std::move(c));
    else out.line(std::move(c));
}

void Interpreter::rawText(const ElementPlan& p)
{
    if (const std::string_view label = literalOf(p.node, Attr::LABEL); !label.empty()) structure.entry(label, {}, p.node.text());
    out.raw(p.node.text(), attrs.flag(p.node, Attr::INDENTED));
}

void Interpreter::separator(const ElementPlan& p)
{
    out.separator(p.node.text(), separatorWidth(attrs, p.node));
}

void Interpreter::section(const ElementPlan& p)
{
    const formatter::SectSpec spec = sectionSpec(attrs, p.node);

    std::optional<formatter::Composition> heading;
    for (const ElementPlan& c : plans.kidsOf(p))
        if (c.type == Element::Type::TITLE && visible(c)) { heading = compose(c); break; }

    const StructureRecorder::Scope shape = structure.section(literalOf(p.node, Attr::LABEL), heading ? heading->text.text() : std::string_view());

    const formatter::SectionState state = out.sectionBegin(spec, std::move(heading));
    for (const ElementPlan& c : plans.kidsOf(p))
        if (c.type != Element::Type::TITLE) node(c);
    out.sectionEnd(state);
}

void Interpreter::kv(const ElementPlan& p)
{
    const Node n = p.node;
    const formatter::KvSpec spec = kvSpec(attrs, n);

    std::string_view sep = literalOf(n, Attr::SEP);
    if (sep.empty()) sep = ": ";

    const size_t saved = out.indentPush(attrs.number(n, Attr::INDENT).value_or(0), false);
    out.kvBlockBegin(spec);
    for (const ElementPlan& e : plans.kidsOf(p))
        if (e.type == Element::Type::KV_E && visible(e))
        {
            formatter::Composition value = compose(e);
            const std::string key = attrs.text(e.node, Attr::KEY);
            structure.entry(literalOf(e.node, Attr::LABEL), key, value.text.text());
            out.kv(key, sep, std::move(value));
        }
    out.kvBlockEnd();
    out.indentPop(saved);
}

void Interpreter::legend(const ElementPlan& p)
{
    const Node n = p.node;
    const formatter::LegendSpec spec = legendSpec(attrs, n);

    const size_t saved = out.indentPush(attrs.number(n, Attr::INDENT).value_or(0), false);
    // A heading that does not end in a space gets one, so the first entry does not run into it.
    std::string heading = attrs.text(n, Attr::HEADING);
    if (!heading.empty() && heading.back() != ' ' && !attrs.flag(n, Attr::HEADING_ALONE)) heading.push_back(' ');
    formatter::Legend l(out, heading, spec);
    for (const ElementPlan& e : plans.kidsOf(p))
    {
        if (!visible(e)) continue;
        if (e.type == Element::Type::BREAK) l.brk();
        else if (e.type == Element::Type::LEGEND_E) l.entry(attrs.text(e.node, Attr::CODE), compose(e));
    }
    l.finish();
    out.indentPop(saved);
}

void Interpreter::repeat(const ElementPlan& p)
{
    plans.ensure(p);
    const size_t saved = out.indentPush(attrs.number(p.indent).value_or(0), false);

    size_t shown = 0;
    {
        const StructureRecorder::Scope shape = structure.array(p.label);
        shown = each(p, [&] {
            const StructureRecorder::Scope item = structure.item();
            for (const ElementPlan& c : plans.kidsOf(p))
                if (c.type != Element::Type::SKIP && c.type != Element::Type::EMPTY) node(c);
        });
    }

    if (shown == 0) emptyFallback(p);
    out.indentPop(saved);
}

void Interpreter::list(const ElementPlan& p)
{
    plans.ensure(p);
    const size_t saved = out.indentPush(attrs.number(p.indent).value_or(0), false);

    const StructureRecorder::Scope shape = structure.array(p.label);
    each(p, [&] {
        formatter::Composition c;
        inlineBody(p, c.text);
        structure.element(c.text.text());
        out.line(std::move(c));
    });

    out.indentPop(saved);
}

void Interpreter::emptyFallback(const ElementPlan& p)
{
    for (const ElementPlan& c : plans.kidsOf(p))
        if (c.type == Element::Type::EMPTY)
        {
            const StructureRecorder::Mute silent(structure);
            children(c);
        }
}
}
