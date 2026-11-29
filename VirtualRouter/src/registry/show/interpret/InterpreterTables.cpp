// InterpreterTables.cpp

#include "registry/show/interpret/Interpreter.h"

#include "registry/show/interpret/ElementSpecs.h"
#include "registry/show/format/Legend.h"
#include "registry/show/format/LineBuilder.h"
#include "registry/show/format/Output.h"
#include "registry/show/format/Table.h"
#include "registry/show/interpret/RowMeasure.h"

namespace show
{
void Interpreter::table(const ElementPlan& p)
{
    const Node n = p.node;
    const formatter::TableSpec spec = tableSpec(attrs, n);

    const size_t saved = out.indentPush(attrs.number(n, Attr::INDENT).value_or(0), false);
    formatter::Table t(out, spec);
    {
        const StructureRecorder::Scope shape = structure.table(literalOf(n, Attr::LABEL));
        columns(p, t);

        // A table that streams has its rows produced twice: measured first and written second.
        if (streamsTable(p))
        {
            t.beginMeasuring();
            tableRows(p, t);
            t.beginStreaming();
        }
        tableRows(p, t);
    }

    const size_t rows = t.rowCount();
    t.flush();

    if (rows == 0) emptyFallback(p);
    out.indentPop(saved);
}

void Interpreter::tableRows(const ElementPlan& p, formatter::Table& t)
{
    for (const ElementPlan& part : plans.kidsOf(p))
    {
        if (!visible(part)) continue;

        if (part.type == Element::Type::THEAD)
            t.rawHeader(compose(part));
        else if (part.type == Element::Type::ROW)
            row(part, t);
        else if (part.type == Element::Type::ROWS)
        {
            if (!rowsBound(part, t)) each(part, [&] { row(part, t); });
        }
    }
}

bool Interpreter::streamsTable(const ElementPlan& p)
{
    if (streamThreshold == SIZE_MAX || structure.active()) return false;
    if (streamThreshold == 0) return true;

    // A table is as long as the lists its rows are read from.
    size_t listed = 0;
    for (const ElementPlan& part : plans.kidsOf(p))
    {
        if (part.type != Element::Type::ROWS || !visible(part)) continue;
        plans.ensureIn(part);
        ShowContext::ListRef list;
        if (part.inVar && part.inExpr->listRef(values, list)) listed += list.count;
    }
    return listed >= streamThreshold;
}

void Interpreter::columns(const ElementPlan& p, formatter::Table& t)
{
    for (const ElementPlan& child : plans.kidsOf(p))
    {
        if (child.type == Element::Type::TGROUP)
        {
            const formatter::Align align = groupAlign(child.node);
            const size_t id = t.groupBegin(visible(child), attrs.text(child.node, Attr::TITLE), align);
            columns(child, t);
            t.groupEnd(id);
        }
        else if (child.type == Element::Type::COL) column(child, t);
    }
}

void Interpreter::column(const ElementPlan& p, formatter::Table& t)
{
    const formatter::ColSpec spec = columnSpec(attrs, p.node);
    const std::string title = attrs.text(p.node, Attr::TITLE);
    structure.column(literalOf(p.node, Attr::LABEL), title, visible(p));
    t.column(visible(p), title, spec);
}

void Interpreter::row(const ElementPlan& p, formatter::Table& t)
{
    const StructureRecorder::Scope shape = structure.row();
    t.rowBegin();
    rowParts(p, t);
    t.rowEnd();
}

void Interpreter::rowParts(const ElementPlan& p, formatter::Table& t)
{
    for (const ElementPlan& part : plans.kidsOf(p))
    {
        switch (part.type)
        {
            case Element::Type::CELL: rowCell(part, t); break;
            case Element::Type::PREFIX:
                if (visible(part)) t.prefix(compose(part));
                break;
            case Element::Type::SUFFIX:
                if (visible(part)) t.suffix(compose(part));
                break;
            case Element::Type::DETAIL:
                if (visible(part)) t.detailLine(attrs.number(part.node, Attr::INDENT).value_or(2), compose(part));
                break;
            default: break;
        }
    }
}

void Interpreter::rowCell(const ElementPlan& p, formatter::Table& t)
{
    if (!visible(p))
    {
        structure.omittedCell();
        t.cellOmit();
        return;
    }

    // A cell that only writes text is written straight into the table's own pool.
    if (!typed.pending())
        if (const InlineProgram* program = compiler.programFor(p); program && program->plain)
        {
            std::string& pool = t.stage();
            const size_t from = pool.size();
            runPlain(*program, pool);
            structure.cell(std::string_view(pool).substr(from));
            t.commitStaged(from);
            return;
        }

    // Composed into a reusable text the table copies from, so a cell costs no allocation of its own.
    const ScratchPool::Lease cell(scratch);
    inlineInto(p, cell.get());
    structure.cell(cell.get().text());
    t.cell(cell.get());
}

bool Interpreter::rowsBound(const ElementPlan& rows, formatter::Table& t)
{
    BoundRows bound;
    if (!prepareBoundRows(rows, bound)) return false;
    bound.bind(values);
    bound.boundTo = values.cacheStamp();
    t.reserveRows(bound.count, bound.cells.size(), bound.estimatedRowBytes());

    // Measuring only: cells of literals and names read by row are measured from lengths, with nothing spelled or copied.
    if (!t.measuring() || !measureRows(bound, t)) writeBoundRows(bound, t);
    return true;
}

bool Interpreter::prepareBoundRows(const ElementPlan& rows, BoundRows& bound) const
{
    if (structure.active() || typed.pending()) return false;
    plans.ensureIn(rows);
    if (!rows.inVar) return false;
    if (!rows.inExpr->listRef(values, bound.list)) return false;
    bound.count = bound.list.count;
    bound.scope = rows.scope;

    // Cells and nothing else, which also rules out a `skip`.
    for (const ElementPlan& c : plans.kidsOf(rows))
        if (c.type != Element::Type::CELL) return false;

    for (const ElementPlan& c : plans.kidsOf(rows))
    {
        plans.ensure(c);
        if (!c.ifCmd.empty() || !c.unlessCmd.empty()) return false;
        const InlineProgram* program = compiler.programFor(c);
        if (!program) return false;
        bound.cells.push_back(BoundCell{&c, program, std::vector<ShowContext::ColumnRef>(program->ops.size()), {}, {}, {}});
    }
    return true;
}
}
