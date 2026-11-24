/**
 * @file BoundRows.h
 * @brief A ROWS element bound for writing: every name its cells read, looked up once and then read by position.
 * @ingroup SHOW
 */

#ifndef SHOW_BOUND_ROWS_H
#define SHOW_BOUND_ROWS_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "registry/show/interpret/InlineProgram.h"

namespace show
{
/// @brief One cell of a ROWS element, bound: its program, where each name it reads lives, and its own conditions.
struct BoundCell
{
    const ElementPlan* plan;
    const InlineProgram* program;
    std::vector<ShowContext::ColumnRef> binds; ///< One per op, used by the ops that read a name.
    ShowContext::ColumnRef ifBind, unlessBind; ///< The cell's own `if` and `unless`, when each is one plain name.

    /// @brief A literal, and the bound name that follows it: what a plain cell is written from.
    struct Segment
    {
        std::string_view literal;
        ShowContext::ColumnRef bound;
        bool reads = false;
    };
    std::vector<Segment> segments;
    bool simple = false; ///< Written from @c segments alone: no condition of its own, and nothing but text and names.
    bool direct = false; ///< Every op is text, a bound name or a condition on one, so the cell can be written through a pointer.
};

/// @brief The text of one name read by row, for the row of the table being written.
struct RowMemo
{
    size_t row = SIZE_MAX;
    std::string text;
};

/// @brief One ROWS element: its cells, where their names live, and the list its rows come from.
struct BoundRows
{
    std::vector<BoundCell> cells;
    std::vector<RowMemo> memos;           ///< One per distinct name read by row, shared by the names that read it.
    ShowContext::ListRef list;            ///< The rows themselves: values, or a column of texts.
    const RowSource* rowSource = nullptr; ///< The list the names are read from by row; null when none is.
    size_t count = 0;                     ///< Rows to write.
    uint32_t scope = 0;                   ///< The key each item is entered under.
    uint64_t boundTo = 0;                 ///< The cache stamp the names were bound against.

    /// @brief Looks up where each name a cell reads lives and how the cell can be written; call again when the cache changes.
    void bind(const ShowContext& values);

    /// @brief The child row @p row's names are read from; null when none is read by row.
    const void* childAt(size_t row) const { return rowSource ? rowSource->at(rowSource->kids, row) : nullptr; }

    /**
     * @brief The text a row will take, estimated from the format alone.
     *
     * Each literal counts as it is, and each name read as the most its type allows (or a guess for a string). A cell that
     * chooses between spans counts them all, which only makes the estimate high.
     *
     * @return The estimate in bytes.
     */
    size_t estimatedRowBytes() const;
};
}

#endif // SHOW_BOUND_ROWS_H
