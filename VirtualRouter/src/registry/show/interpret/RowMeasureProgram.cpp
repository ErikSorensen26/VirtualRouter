// RowMeasureProgram.cpp

#include "registry/show/interpret/RowMeasureProgram.h"

#include <algorithm>

namespace show::measure
{
namespace
{
// Appends a jump that tests name; its target is filled in once known.
void appendTest(Program& program, Op::Kind kind, const ShowContext::ColumnRef& name)
{
    program.plainConditions = program.plainConditions && name.readers.truthPlain;
    program.ops.push_back(Op{kind, name.slot, 0});
}

// Appends the ops of a cell's inline program; false when one reads other than by row.
bool compileContent(const BoundCell& cell, Program& program)
{
    std::vector<Op>& out = program.ops;
    const std::vector<InlineOp>& ops = cell.program->ops;
    std::vector<size_t> where(ops.size() + 1); // where each inline op landed, to retarget the jumps
    std::vector<size_t> jumps;                 // inline op indices of the jumps
    for (size_t at = 0; at < ops.size(); ++at)
    {
        where[at] = out.size();
        const InlineOp& op = ops[at];
        const ShowContext::ColumnRef& name = cell.binds[at];
        switch (op.code)
        {
            case InlineOp::Code::LITERAL:
                if (op.text.find('\n') != std::string_view::npos) return false;
                out.push_back(Op{Op::Kind::LITERAL, static_cast<uint32_t>(op.text.size()), 0});
                break;
            case InlineOp::Code::READ:
                if (!name.row) return false;
                out.push_back(Op{Op::Kind::NAME, name.slot, 0});
                break;
            case InlineOp::Code::DURATION:
                if (!name.row) return false;
                out.push_back(Op{Op::Kind::DURATION, name.slot, op.target});
                break;
            case InlineOp::Code::JUMP_IF_NOT:
            case InlineOp::Code::JUMP_IF:
                if (!name.row) return false;
                jumps.push_back(at);
                appendTest(program, op.code == InlineOp::Code::JUMP_IF ? Op::Kind::JUMP_IF_TRUE : Op::Kind::JUMP_IF_FALSE, name);
                break;
            case InlineOp::Code::MARK:
            case InlineOp::Code::STYLE: break;
            default: return false;
        }
    }
    where[ops.size()] = out.size();
    for (const size_t at : jumps) out[where[at]].b = static_cast<uint32_t>(where[ops[at].target]);
    return true;
}

// Appends the ops of one cell, its own conditions included; false when it cannot be measured from lengths.
bool compileCell(const BoundCell& cell, Program& program)
{
    // The cell's own conditions both skip to its end.
    std::vector<size_t> skips;
    if (cell.plan->ifExpr)
    {
        if (!cell.ifBind.row) return false;
        skips.push_back(program.ops.size());
        appendTest(program, Op::Kind::JUMP_IF_FALSE, cell.ifBind);
    }
    if (cell.plan->unlessExpr)
    {
        if (!cell.unlessBind.row) return false;
        skips.push_back(program.ops.size());
        appendTest(program, Op::Kind::JUMP_IF_TRUE, cell.unlessBind);
    }

    if (!compileContent(cell, program)) return false;

    const auto end = static_cast<uint32_t>(program.ops.size());
    program.ops.push_back(Op{Op::Kind::CELL_END, 0, 0});
    for (const size_t at : skips) program.ops[at].b = end;
    return true;
}

// Turns a Program's jumps into the bit sets its adds run under.
class Masker
{
public:
    Masker(const Program& program, size_t cells) : program(program) { out.cells.resize(cells); }

    std::optional<Masked> run()
    {
        for (size_t at = 0; at < program.ops.size(); ++at)
        {
            leaveEndedSkips(at);
            if (!add(program.ops[at], at)) return std::nullopt;
        }
        flush();
        if (cell != out.cells.size()) return std::nullopt;
        return std::move(out);
    }

private:
    // A skip that is open: where it lands, and the test that must pass to be inside it.
    struct Skip
    {
        uint32_t target;
        uint64_t bit;
    };

    bool add(const Op& op, size_t at)
    {
        switch (op.kind)
        {
            case Op::Kind::LITERAL: addLiteral(op.a); return true;
            case Op::Kind::NAME: addName(op.a); return true;
            case Op::Kind::DURATION: addTerm(Masked::Term::Kind::DURATION, op.a, op.b); return true;
            case Op::Kind::JUMP_IF_FALSE:
            case Op::Kind::JUMP_IF_TRUE: return openSkip(op, at);
            case Op::Kind::CELL_END: return endCell();
        }
        return false;
    }

    // Literals under one mask are summed before they become a term.
    void addLiteral(uint32_t length)
    {
        if (pending && pendingMask != mask) flush();
        pendingMask = mask;
        pending += length;
    }

    // A name carries the literal bytes just before it, when they run under the same mask.
    void addName(uint32_t slot)
    {
        uint32_t literal = 0;
        if (pending && pendingMask == mask)
        {
            literal = static_cast<uint32_t>(pending);
            pending = 0;
        }
        else flush();
        out.terms.push_back(Masked::Term{mask, Masked::Term::Kind::NAME, slot, literal});
    }

    void addTerm(Masked::Term::Kind kind, uint32_t a, uint32_t b)
    {
        flush();
        out.terms.push_back(Masked::Term{mask, kind, a, b});
    }

    // The literals held so far: part of the cell's base when nothing guards them, else a term.
    void flush()
    {
        if (!pending) return;
        if (pendingMask == 0) out.cells[cell].base += static_cast<uint32_t>(pending);
        else out.terms.push_back(Masked::Term{pendingMask, Masked::Term::Kind::LITERAL, static_cast<uint32_t>(pending), 0});
        pending = 0;
    }

    bool openSkip(const Op& op, size_t at)
    {
        flush();
        const std::optional<uint64_t> bit = bitFor(op.a, op.kind == Op::Kind::JUMP_IF_FALSE);
        const bool nests = op.b > at && (skips.empty() || op.b <= skips.back().target);
        if (!bit || !nests) return false;
        skips.push_back(Skip{op.b, *bit});
        mask |= *bit;
        return true;
    }

    void leaveEndedSkips(size_t at)
    {
        bool left = false;
        while (!skips.empty() && skips.back().target <= at)
        {
            skips.pop_back();
            left = true;
        }
        if (!left) return;
        flush();
        mask = 0;
        for (const Skip& skip : skips) mask |= skip.bit;
    }

    std::optional<uint64_t> bitFor(uint32_t slot, bool wanted)
    {
        for (const Masked::Test& test : out.tests)
            if (test.slot == slot && test.wanted == wanted) return test.bit;
        if (out.tests.size() == 64) return std::nullopt;
        const uint64_t bit = uint64_t{1} << out.tests.size();
        out.tests.push_back(Masked::Test{program.slots[slot].truth, slot, bit, wanted});
        return bit;
    }

    bool endCell()
    {
        flush();
        if (cell >= out.cells.size()) return false;
        out.cells[cell].begin = firstTerm;
        out.cells[cell].end = static_cast<uint32_t>(out.terms.size());
        ++cell;
        firstTerm = static_cast<uint32_t>(out.terms.size());
        mask = 0;
        skips.clear();
        return true;
    }

    const Program& program;
    Masked out;
    std::vector<Skip> skips;
    uint64_t mask = 0;                 // The tests every add made now runs under.
    uint64_t pending = 0, pendingMask = 0; // Literal bytes not yet turned into a term, and their mask.
    size_t cell = 0;                   // The cell being compiled.
    uint32_t firstTerm = 0;            // Its first term.
};
}

std::optional<Program> compile(const BoundRows& bound)
{
    Program program;
    program.slots.resize(bound.memos.size());
    for (const BoundCell& cell : bound.cells)
    {
        // Every read of one name shares a slot, and so one set of readers.
        for (const ShowContext::ColumnRef* name : {&cell.ifBind, &cell.unlessBind})
            if (name->row) program.slots[name->slot] = name->readers;
        for (const ShowContext::ColumnRef& name : cell.binds)
            if (name.row) program.slots[name.slot] = name.readers;
    }

    program.ops.reserve(bound.cells.size() * 8);
    for (const BoundCell& cell : bound.cells)
        if (!compileCell(cell, program)) return std::nullopt;
    return program;
}

std::optional<Masked> mask(const Program& program, size_t cells)
{
    return Masker(program, cells).run();
}
}
