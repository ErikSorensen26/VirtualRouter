/**
 * @file RowMeasure.h
 * @brief Measures the columns of a table's rows from lengths alone, with nothing spelled or copied.
 * @ingroup SHOW
 */

#ifndef SHOW_ROW_MEASURE_H
#define SHOW_ROW_MEASURE_H

#include "registry/show/interpret/BoundRows.h"
#include "registry/show/format/Table.h"

namespace show
{
/**
 * @brief Measures the widest line of every cell of @p bound and merges it into @p table.
 *
 * A measure-only table runs this before its first line so its columns are exact. It can only measure cells made of
 * literals and names read by row.
 *
 * @param bound The bound rows.
 * @param table Table that receives the widths.
 * @return False, with nothing merged, when some cell needs more than that; the rows are then measured the ordinary way.
 */
bool measureRows(const BoundRows& bound, formatter::Table& table);
}

#endif // SHOW_ROW_MEASURE_H
