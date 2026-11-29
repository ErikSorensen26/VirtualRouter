/**
 * @file TableLayout.h
 * @brief The resolved widths of one table; private to the table's sources.
 * @ingroup SHOW
 */

#ifndef SHOW_TABLE_LAYOUT_H
#define SHOW_TABLE_LAYOUT_H

#include <optional>
#include <utility>
#include <vector>

#include "registry/show/format/Table.h"

namespace show::formatter
{
struct Table::Layout
{
    std::vector<size_t> visible;
    std::vector<size_t> widths;
    std::vector<size_t> gaps;
    std::vector<size_t> headerWidths;
    std::vector<size_t> starts;
    std::vector<std::optional<std::pair<size_t, size_t>>> groupSpans;
    size_t prefixWidth = 0;
    bool headerOverPrefix = false;
    std::vector<size_t> dataWidths;     ///< The widest line of each visible column's cells.

    /// @brief Where one visible column's field is in a line and how its cell sits in it; the same for every row.
    struct Slot
    {
        uint32_t index;                 ///< The column's index, which is also the index of its cell in a row.
        size_t start;                   ///< Offset of the field from the start of the line, indent included.
        size_t width;
        Align align;
    };
    std::vector<Slot> slots;
    size_t lineWidth = 0;               ///< Length of a full line, indent included, with no prefix wider than the gutter.
    bool fits = false;                  ///< Every cell of every row fits its column on one line, and no row has a detail line.

    size_t headerStart(size_t slot) const { return headerOverPrefix && slot == 0 ? 0 : starts[slot]; }
    size_t headerWidth(size_t slot) const { return headerOverPrefix && slot == 0 ? prefixWidth + widths[0] : widths[slot]; }

    size_t totalWidth() const
    {
        size_t total = prefixWidth;
        for (size_t slot = 0; slot < widths.size(); ++slot) total += widths[slot] + gaps[slot];
        return total;
    }
};
}

#endif // SHOW_TABLE_LAYOUT_H
