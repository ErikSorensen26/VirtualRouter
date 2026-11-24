// RowWriter.cpp
//
// Writing a table's rows from bound names. A cell is written the cheapest of three ways: text and bound names in one
// copy, its program run through a pointer into the table's pool (the common shape), or its program run the ordinary
// way, which may also style.

#include "registry/show/interpret/Interpreter.h"

#include <cstring>

#include "registry/show/format/Legend.h"
#include "registry/show/format/LineBuilder.h"
#include "registry/show/format/Output.h"
#include "registry/show/format/Table.h"

namespace show
{
class Interpreter::RowWriter
{
public:
    RowWriter(const Interpreter& interpreter, BoundRows& bound, formatter::Table& table)
        : interpreter(interpreter), values(interpreter.values), bound(bound), table(table) {}

    void write()
    {
        for (row = 0; row < bound.count; ++row) writeRow();
    }

private:
    using Name = ShowContext::ColumnRef;
    using Code = InlineOp::Code;

    void writeRow()
    {
        if (values.cacheStamp() != bound.boundTo)
        {
            bound.bind(values);
            bound.boundTo = values.cacheStamp();
        }
        entered = false;
        if (bound.rowSource) child = bound.childAt(row);

        table.rowBegin();
        for (const BoundCell& cell : bound.cells) writeCell(cell);
        table.rowEnd();
        if (entered) values.leave();
    }

    void writeCell(const BoundCell& cell)
    {
        const ElementPlan& c = *cell.plan;
        if ((c.ifExpr && !holds(cell.ifBind, *c.ifExpr)) || (c.unlessExpr && holds(cell.unlessBind, *c.unlessExpr)))
        {
            table.cellOmit();
            return;
        }
        if (cell.simple) writeSegments(cell);
        else if (!cell.direct || !writeDirect(cell)) writeProgram(cell);
    }

    // The walker's per-item state is entered only for what cannot be read by position, and only once for the row.
    void enter()
    {
        if (entered) return;
        entered = true;
        if (bound.list.value) values.enter(bound.scope, row, &bound.list.value->items[row]);
        else
        {
            Value item;
            item.text = std::string(bound.list.column.text(row));
            values.enter(bound.scope, row, std::move(item));
        }
    }

    std::string_view textOf(const Name& name)
    {
        if (name.row)
        {
            RowMemo& memo = bound.memos[name.slot];
            if (memo.row != row)
            {
                memo.row = row;
                memo.text.clear();
                name.readers.read(child, memo.text);
            }
            return memo.text;
        }
        if (name.flat) return name.column.text(row);
        return name.perItem ? std::string_view(name.value->items[row].text) : std::string_view(name.value->text);
    }

    bool truthOf(const Name& name)
    {
        if (name.row) return truthyText(textOf(name));
        if (name.flat) return truthyCell(name.column, row);
        return truthy(name.perItem ? name.value->items[row] : *name.value);
    }

    // A condition's answer: read by position when its name is bound, else evaluated with the item entered.
    bool holds(const Name& name, const Expression& condition)
    {
        if (name.bound()) return truthOf(name);
        enter();
        return condition.holds(values);
    }

    // The text of the one name a READ or DURATION op reads.
    std::string_view nameText(const Name& name, const Expression& expr)
    {
        if (name.bound()) return textOf(name);
        enter();
        const Value* v = expr.peekVariable(values);
        return v ? std::string_view(v->text) : std::string_view();
    }

    void writeSegments(const BoundCell& cell)
    {
        std::string& pool = table.stage();
        const size_t from = pool.size();
        size_t total = 0;
        for (const BoundCell::Segment& s : cell.segments) total += s.literal.size() + (s.reads ? textOf(s.bound).size() : 0);
        pool.resize_and_overwrite(from + total, [&](char* data, size_t) {
            char* at = data + from;
            for (const BoundCell::Segment& s : cell.segments)
            {
                if (!s.literal.empty())
                {
                    std::memcpy(at, s.literal.data(), s.literal.size());
                    at += s.literal.size();
                }
                if (s.reads)
                {
                    const std::string_view text = textOf(s.bound);
                    if (!text.empty()) std::memcpy(at, text.data(), text.size());
                    at += text.size();
                }
            }
            return from + total;
        });
        table.commitStaged(from);
    }

    // Writes through a pointer into a window of the pool; false, with nothing written, for a cell that does not fit it.
    bool writeDirect(const BoundCell& cell)
    {
        constexpr size_t WINDOW = 384;
        std::string& pool = table.stage();
        const size_t from = pool.size();
        bool fitted = false;
        pool.resize_and_overwrite(from + WINDOW, [&](char* data, size_t) {
            char* const begin = data + from;
            const char* const end = copyOps(cell, begin, begin + WINDOW);
            fitted = end != nullptr;
            return fitted ? from + static_cast<size_t>(end - begin) : from;
        });
        if (fitted) table.commitStaged(from);
        return fitted;
    }

    // Runs a direct cell's ops into [at, limit); returns the end of what was written, or null when it did not fit.
    char* copyOps(const BoundCell& cell, char* at, const char* limit)
    {
        const auto copy = [&](std::string_view text) {
            if (text.size() > static_cast<size_t>(limit - at)) return false;
            if (!text.empty()) std::memcpy(at, text.data(), text.size());
            at += text.size();
            return true;
        };

        const std::vector<InlineOp>& ops = cell.program->ops;
        for (size_t next = 0; next < ops.size();)
        {
            const InlineOp& op = ops[next];
            const Name& name = cell.binds[next++];
            switch (op.code)
            {
                case Code::LITERAL:
                    if (!copy(op.text)) return nullptr;
                    break;
                case Code::READ:
                    if (!copy(textOf(name))) return nullptr;
                    break;
                case Code::DURATION:
                {
                    static thread_local std::string spelled;
                    spelled.clear();
                    appendDuration(spelled, textOf(name), op.target);
                    if (!copy(spelled)) return nullptr;
                    break;
                }
                case Code::JUMP_IF_NOT: if (!truthOf(name)) next = op.target; break;
                case Code::JUMP_IF: if (truthOf(name)) next = op.target; break;
                default: break;
            }
        }
        return at;
    }

    // A plain cell is written into the table's pool; any other into a reusable styled text the table copies from.
    void writeProgram(const BoundCell& cell)
    {
        if (cell.program->plain)
        {
            std::string& pool = table.stage();
            const size_t from = pool.size();
            runCell(cell, pool, nullptr);
            table.commitStaged(from);
            return;
        }
        const ScratchPool::Lease lease(interpreter.scratch);
        formatter::StyledText& styled = lease.get();
        runCell(cell, styled.buffer(), &styled);
        table.cell(styled);
    }

    // Interpreter::runOps() for a bound cell; styled, which owns buffer, is null only for a plain program.
    void runCell(const BoundCell& cell, std::string& buffer, formatter::StyledText* styled)
    {
        size_t marks[InlineProgram::MAX_MARKS];
        size_t depth = 0;
        const std::vector<InlineOp>& ops = cell.program->ops;
        for (size_t next = 0; next < ops.size();)
        {
            const InlineOp& op = ops[next];
            const Name& name = cell.binds[next++];
            switch (op.code)
            {
                case Code::LITERAL: buffer.append(op.text); break;
                case Code::READ: buffer.append(nameText(name, *op.expr)); break;
                case Code::EVAL: enter(); buffer.append(op.expr->evaluate(values).text); break;
                case Code::JUMP_IF_NOT: if (!holds(name, *op.expr)) next = op.target; break;
                case Code::JUMP_IF: if (holds(name, *op.expr)) next = op.target; break;
                case Code::DURATION: appendDuration(buffer, nameText(name, *op.expr), op.target); break;
                case Code::CHILD: enter(); interpreter.inlineInto(*op.plan, *styled); break;
                case Code::CHILD_IF_VISIBLE:
                    enter();
                    if (interpreter.visible(*op.plan)) interpreter.inlineInto(*op.plan, *styled);
                    break;
                case Code::MARK: marks[depth++] = buffer.size(); break;
                case Code::STYLE: styled->applyStyle(marks[--depth], op.style); break;
            }
        }
    }

    const Interpreter& interpreter;
    ShowContext& values;
    BoundRows& bound;
    formatter::Table& table;
    size_t row = 0;
    const void* child = nullptr; // The child of the row being written, when its names are read by row.
    bool entered = false;        // Whether the walker's per-item state is entered for this row.
};

void Interpreter::writeBoundRows(BoundRows& bound, formatter::Table& t) const
{
    RowWriter(*this, bound, t).write();
}
}
