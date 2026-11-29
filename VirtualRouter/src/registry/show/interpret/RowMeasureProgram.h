/**
 * @file RowMeasureProgram.h
 * @brief The two compiled forms a table's rows are measured from; private to the row measurer.
 * @ingroup SHOW
 */

#ifndef SHOW_ROW_MEASURE_PROGRAM_H
#define SHOW_ROW_MEASURE_PROGRAM_H

#include <cstdint>
#include <optional>
#include <vector>

#include "registry/show/interpret/BoundRows.h"

namespace show::measure
{
/// @brief One step of the flat program a row is measured with.
struct Op
{
    enum class Kind : uint8_t
    {
        LITERAL,       ///< Adds @c a bytes.
        NAME,          ///< Adds the length of the name in slot @c a.
        JUMP_IF_FALSE, ///< Goes to op @c b unless the name in slot @c a is true.
        JUMP_IF_TRUE,  ///< Goes to op @c b when the name in slot @c a is true.
        DURATION,      ///< Adds the length of the name in slot @c a spelled as a duration of style @c b.
        CELL_END       ///< The cell's length is complete.
    };

    Kind kind;
    uint32_t a;
    uint32_t b;
};

/// @brief Every cell of a row as one array of plain words, so a row is walked without touching a plan or a bound entry.
struct Program
{
    std::vector<Op> ops;
    std::vector<PropReaders> slots;  ///< The readers of each name read by row, by memo slot.
    bool plainConditions = true;     ///< Every condition is a data member, so reading one has no side effect.
};

/// @brief The program of @p bound; nullopt when a cell holds anything but literals and names read by row.
std::optional<Program> compile(const BoundRows& bound);

/**
 * @brief A Program with no dispatch and no data-dependent branch.
 *
 * Every jump is a properly nested forward skip, so each add runs under a fixed set of truth tests. One pass computes
 * the tests' bits for a row; a cell is then its base plus every term whose bit set is contained in them.
 */
struct Masked
{
    /// @brief One truth test: bit @c bit is set when the reader's answer equals @c wanted.
    struct Test
    {
        PropReaders::TruthFn truth;
        uint32_t slot;
        uint64_t bit;
        bool wanted;
    };

    /// @brief One add made when every bit of @c mask is set.
    struct Term
    {
        enum class Kind : uint8_t { LITERAL, NAME, DURATION };
        uint64_t mask;
        Kind kind;
        uint32_t a;      ///< LITERAL: its length. NAME, DURATION: the slot.
        uint32_t b;      ///< NAME: literal bytes added with it. DURATION: the style.
    };

    /// @brief One cell: the bytes it always takes, and its range of terms.
    struct Cell
    {
        uint32_t base = 0, begin = 0, end = 0;
    };

    std::vector<Test> tests;
    std::vector<Term> terms;
    std::vector<Cell> cells;
};

/// @brief The masked form of @p program; nullopt when it needs more than 64 tests or its jumps do not nest.
std::optional<Masked> mask(const Program& program, size_t cells);
}

#endif // SHOW_ROW_MEASURE_PROGRAM_H
