// BoundRows.cpp

#include "registry/show/interpret/BoundRows.h"

#include <algorithm>

namespace show
{
namespace
{
// What a string, whose length nothing bounds, is guessed to take.
constexpr size_t GUESSED_BYTES = 32;

bool readsName(InlineOp::Code code)
{
    return code == InlineOp::Code::READ || code == InlineOp::Code::DURATION ||
           code == InlineOp::Code::JUMP_IF || code == InlineOp::Code::JUMP_IF_NOT;
}

// Looks up the names the cells of one loop read; names read by row share a memo slot with every read of the same name.
struct NameBinder
{
    const ShowContext& values;
    uint32_t scope;
    size_t count;
    std::vector<uint32_t> slotNames;

    void bind(const Expression* expr, ShowContext::ColumnRef& out)
    {
        out = ShowContext::ColumnRef{};
        if (expr && expr->variable()) expr->bindColumn(values, scope, count, out);
        if (!out.row) return;

        const auto shared = std::ranges::find(slotNames, out.tok);
        out.slot = static_cast<uint32_t>(shared - slotNames.begin());
        if (shared == slotNames.end()) slotNames.push_back(out.tok);
    }

    void bind(BoundCell& cell)
    {
        const std::vector<InlineOp>& ops = cell.program->ops;
        for (size_t at = 0; at < ops.size(); ++at)
            if (readsName(ops[at].code)) bind(ops[at].expr, cell.binds[at]);
        bind(cell.plan->ifExpr, cell.ifBind);
        bind(cell.plan->unlessExpr, cell.unlessBind);
    }
};

bool conditional(const BoundCell& cell)
{
    return cell.plan->ifExpr || cell.plan->unlessExpr;
}

// A cell with no condition of its own whose every op is text or a bound name is written in one go.
void planSegments(BoundCell& cell)
{
    cell.segments.clear();
    cell.simple = !conditional(cell) && cell.program->plain;
    const std::vector<InlineOp>& ops = cell.program->ops;
    BoundCell::Segment segment;
    for (size_t at = 0; cell.simple && at < ops.size(); ++at)
    {
        const InlineOp& op = ops[at];
        const ShowContext::ColumnRef& name = cell.binds[at];
        if (op.code == InlineOp::Code::LITERAL)
        {
            // Two literals in a row take a segment each.
            if (!segment.literal.empty()) cell.segments.push_back(segment);
            segment = BoundCell::Segment{};
            segment.literal = op.text;
        }
        else if (op.code == InlineOp::Code::READ && name.bound() && (!name.flat || name.column.texts()))
        {
            segment.bound = name;
            segment.reads = true;
            cell.segments.push_back(segment);
            segment = BoundCell::Segment{};
        }
        else cell.simple = false;
    }
    if (cell.simple && !segment.literal.empty()) cell.segments.push_back(segment);
}

bool writableDirectly(const BoundCell& cell)
{
    if (!cell.program->plain || conditional(cell)) return false;
    const std::vector<InlineOp>& ops = cell.program->ops;
    for (size_t at = 0; at < ops.size(); ++at)
    {
        if (ops[at].code == InlineOp::Code::LITERAL) continue;
        if (!readsName(ops[at].code) || !cell.binds[at].bound()) return false;
    }
    return true;
}
}

void BoundRows::bind(const ShowContext& values)
{
    NameBinder binder{values, scope, count, {}};
    for (BoundCell& cell : cells)
    {
        binder.bind(cell);
        planSegments(cell);
        cell.direct = writableDirectly(cell);
    }

    memos.assign(binder.slotNames.size(), RowMemo{});
    rowSource = nullptr;
    for (const BoundCell& cell : cells)
        for (const ShowContext::ColumnRef& name : cell.binds)
            if (name.row) rowSource = name.row;
}

size_t BoundRows::estimatedRowBytes() const
{
    size_t estimate = 0;
    for (const BoundCell& cell : cells)
    {
        const std::vector<InlineOp>& ops = cell.program->ops;
        for (size_t at = 0; at < ops.size(); ++at)
        {
            switch (ops[at].code)
            {
                case InlineOp::Code::LITERAL: estimate += ops[at].text.size(); break;
                case InlineOp::Code::READ:
                case InlineOp::Code::DURATION:
                case InlineOp::Code::EVAL:
                case InlineOp::Code::CHILD:
                case InlineOp::Code::CHILD_IF_VISIBLE: estimate += GUESSED_BYTES; break;
                default: break;
            }
        }
    }
    return estimate;
}
}
