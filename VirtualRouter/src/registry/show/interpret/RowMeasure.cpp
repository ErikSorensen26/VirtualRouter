// RowMeasure.cpp
//
// A row is measured from lengths only, and every length comes from the same list of children. Each prop is scanned over
// a run of rows at once, so its length function inlines into a tight loop over the children rather than being called
// through a pointer per row. There are three ways to run the rows, fastest first:
//   measureByCombination  up to eight truth tests: what each combination of answers adds is worked out once.
//   measureByTerms        up to 64 tests: each cell sums the terms its row's answers select.
//   measureByProgram      any other rows, getters included: the flat program, which reads a condition only when the
//                         ordinary walk would.
// Each returns false when some text holds a newline, so a row cannot be measured as one line per cell.

#include "registry/show/interpret/RowMeasure.h"

#include <cstdint>
#include <string>
#include <vector>

#include "registry/show/interpret/RowMeasureProgram.h"

namespace show
{
namespace
{
constexpr size_t MAX_ENUMERATED_TESTS = 8;

// Measures a duration, which has to be spelled, into buffers reused from row to row.
struct DurationLength
{
    std::string seconds, spelled;

    uint32_t operator()(PropReaders::Reader read, const void* child, uint32_t style)
    {
        seconds.clear();
        read(child, seconds);
        spelled.clear();
        appendDuration(spelled, seconds, style);
        return static_cast<uint32_t>(spelled.size());
    }
};

inline void widen(size_t& widest, uint32_t length)
{
    if (length > widest) widest = length;
}

// What one cell adds under one combination of answers: literal bytes, names to measure and durations to spell.
struct CellPlan
{
    uint32_t literal, nameBegin, nameCount, durationBegin, durationCount;
};

struct NameEntry
{
    PropReaders::LenFn length;
    uint32_t literal;
};

struct DurationEntry
{
    PropReaders::Reader read;
    uint32_t style;
};

// Every combination of answers worked out; the plans of one combination are adjacent, so a row's sit in a cache line or two.
struct Combinations
{
    std::vector<CellPlan> plans; // Indexed by combination * cells + cell.
    std::vector<NameEntry> names;
    std::vector<DurationEntry> durations;
};

Combinations enumerate(const measure::Program& program, const measure::Masked& masked)
{
    const size_t combinations = size_t{1} << masked.tests.size();
    const size_t cells = masked.cells.size();
    Combinations out;
    out.plans.resize(combinations * cells);
    for (size_t combination = 0; combination < combinations; ++combination)
        for (size_t c = 0; c < cells; ++c)
        {
            const measure::Masked::Cell& cell = masked.cells[c];
            uint32_t literal = cell.base;
            const size_t firstName = out.names.size(), firstDuration = out.durations.size();
            for (uint32_t t = cell.begin; t < cell.end; ++t)
            {
                const measure::Masked::Term& term = masked.terms[t];
                if ((term.mask & ~static_cast<uint64_t>(combination)) != 0) continue;
                switch (term.kind)
                {
                    case measure::Masked::Term::Kind::LITERAL: literal += term.a; break;
                    case measure::Masked::Term::Kind::NAME: out.names.push_back(NameEntry{program.slots[term.a].length, term.b}); break;
                    case measure::Masked::Term::Kind::DURATION: out.durations.push_back(DurationEntry{program.slots[term.a].read, term.b}); break;
                }
            }
            out.plans[combination * cells + c] = CellPlan{
                literal, static_cast<uint32_t>(firstName), static_cast<uint32_t>(out.names.size() - firstName),
                static_cast<uint32_t>(firstDuration), static_cast<uint32_t>(out.durations.size() - firstDuration)};
        }
    return out;
}

// Each row computes its condition bits and then adds only what that combination needs: no per-term test, no kind
// branch, and the reader is resolved once.
bool measureByCombination(const BoundRows& bound, const measure::Program& program, const measure::Masked& masked, std::vector<size_t>& widest)
{
    const Combinations combinations = enumerate(program, masked);
    DurationLength durationLength;

    const measure::Masked::Test* const tests = masked.tests.data();
    const size_t testCount = masked.tests.size();
    const size_t cells = widest.size();
    const NameEntry* const names = combinations.names.data();
    const DurationEntry* const durations = combinations.durations.data();
    const CellPlan* const plans = combinations.plans.data();
    size_t* const widestOf = widest.data();

    bool whole = true;
    for (size_t row = 0; row < bound.count && whole; ++row)
    {
        const void* child = bound.childAt(row);
        uint64_t bits = 0;
        #pragma GCC unroll 6
        for (size_t t = 0; t < testCount; ++t)
            bits |= (tests[t].truth(child) == tests[t].wanted) ? tests[t].bit : 0;
        const CellPlan* plan = plans + static_cast<size_t>(bits) * cells;
        #pragma GCC unroll 4
        for (size_t c = 0; c < cells; ++c, ++plan)
        {
            uint32_t length = plan->literal;
            const NameEntry* name = names + plan->nameBegin;
            for (const NameEntry* const end = name + plan->nameCount; name < end; ++name)
            {
                const size_t one = name->length(child);
                if (one == SIZE_MAX) { whole = false; break; }
                length += name->literal + static_cast<uint32_t>(one);
            }
            if (plan->durationCount != 0)
                for (const DurationEntry* d = durations + plan->durationBegin, *end = d + plan->durationCount; d < end; ++d)
                    length += durationLength(d->read, child, d->style);
            widen(widestOf[c], length);
        }
    }
    return whole;
}

bool measureByTerms(const BoundRows& bound, const measure::Program& program, const measure::Masked& masked, std::vector<size_t>& widest)
{
    DurationLength durationLength;

    const measure::Masked::Test* const tests = masked.tests.data();
    const size_t testCount = masked.tests.size();
    const measure::Masked::Term* const terms = masked.terms.data();
    const measure::Masked::Cell* const cells = masked.cells.data();
    const size_t cellCount = widest.size();
    const PropReaders* const slots = program.slots.data();
    size_t* const widestOf = widest.data();

    bool whole = true;
    for (size_t row = 0; row < bound.count && whole; ++row)
    {
        const void* child = bound.childAt(row);
        uint64_t bits = 0;
        for (size_t t = 0; t < testCount; ++t)
            bits |= (tests[t].truth(child) == tests[t].wanted) ? tests[t].bit : 0;
        for (size_t c = 0; c < cellCount; ++c)
        {
            uint32_t length = cells[c].base;
            const measure::Masked::Term* term = terms + cells[c].begin;
            for (const measure::Masked::Term* const end = terms + cells[c].end; term < end; ++term)
            {
                if ((term->mask & ~bits) != 0) continue;
                if (term->kind == measure::Masked::Term::Kind::LITERAL) length += term->a;
                else if (term->kind == measure::Masked::Term::Kind::NAME)
                {
                    const size_t one = slots[term->a].length(child);
                    if (one == SIZE_MAX) whole = false;
                    else length += term->b + static_cast<uint32_t>(one);
                }
                else length += durationLength(slots[term->a].read, child, term->b);
            }
            widen(widestOf[c], length);
        }
    }
    return whole;
}

bool measureByProgram(const BoundRows& bound, const measure::Program& program, std::vector<size_t>& widest)
{
    using Kind = measure::Op::Kind;
    DurationLength durationLength;

    const measure::Op* const ops = program.ops.data();
    const size_t opCount = program.ops.size();
    const PropReaders* const slots = program.slots.data();

    bool whole = true;
    for (size_t row = 0; row < bound.count && whole; ++row)
    {
        const void* child = bound.childAt(row);
        uint32_t length = 0;
        size_t cell = 0;
        for (size_t at = 0; at < opCount;)
        {
            const measure::Op& op = ops[at++];
            switch (op.kind)
            {
                case Kind::LITERAL: length += op.a; break;
                case Kind::NAME:
                {
                    const size_t one = slots[op.a].length(child);
                    if (one == SIZE_MAX) { whole = false; at = opCount; }
                    else length += static_cast<uint32_t>(one);
                    break;
                }
                case Kind::JUMP_IF_FALSE: if (!slots[op.a].truth(child)) at = op.b; break;
                case Kind::JUMP_IF_TRUE: if (slots[op.a].truth(child)) at = op.b; break;
                case Kind::DURATION: length += durationLength(slots[op.a].read, child, op.b); break;
                case Kind::CELL_END:
                    widen(widest[cell], length);
                    ++cell;
                    length = 0;
                    break;
            }
        }
    }
    return whole;
}
}

bool measureRows(const BoundRows& bound, formatter::Table& table)
{
    const std::optional<measure::Program> program = measure::compile(bound);
    if (!program) return false;

    // The masked forms read every condition for every row, so they are only used when no condition is a getter, which
    // is only safe to read where the ordinary walk would read it.
    std::optional<measure::Masked> masked;
    if (program->plainConditions && !program->ops.empty()) masked = measure::mask(*program, bound.cells.size());

    std::vector<size_t> widest(bound.cells.size(), 0);
    bool whole;
    if (!masked) whole = measureByProgram(bound, *program, widest);
    else if (masked->tests.size() <= MAX_ENUMERATED_TESTS) whole = measureByCombination(bound, *program, *masked, widest);
    else whole = measureByTerms(bound, *program, *masked, widest);

    if (whole) table.mergeMeasured(widest, bound.count);
    return whole;
}
}
