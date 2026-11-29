/**
 * @file Legend.h
 * @brief A heading followed by aligned code/description pairs.
 * @ingroup SHOW
 */

#ifndef SHOW_LEGEND_H
#define SHOW_LEGEND_H

#include <string>
#include <string_view>
#include <vector>

#include "registry/show/format/LineBuilder.h"

namespace show::formatter
{
/**
 * @brief A legend: a heading followed by code/description pairs, aligned on the widest code.
 * @ingroup SHOW
 *
 * Entries are collected first and written to the Builder as a single record by finish(), because the codes can only be
 * aligned once the widest one is known. Nothing is written before finish(), and the legend writes at the builder's
 * indent at that moment.
 */
class Legend
{
public:
    /**
     * @brief A legend that will write to @p builder, under @p heading, laid out per @p spec.
     * @param builder The builder the finished legend is written to; it must outlive this object.
     * @param heading The title, on its own line or at the start of the first entry line.
     * @param spec Code wrapping, the code/description separator, and inline versus one-per-line layout.
     */
    SHOW_ENGINE Legend(Builder& builder, std::string_view heading, const LegendSpec& spec);

    SHOW_ENGINE ~Legend();
    Legend(const Legend&) = delete;
    Legend& operator=(const Legend&) = delete;

    /**
     * @brief Adds one code/description pair.
     * @param code The code, written inside the spec's codeOpen/codeClose and measured for alignment.
     * @param description The text after the separator; the legend itself does not wrap it.
     */
    SHOW_ENGINE void entry(std::string_view code, Composition description);

    /// @brief Ends the current output line after the entry added last, whatever the inline layout would do.
    SHOW_ENGINE void brk();

    /**
     * @brief Writes the heading and all entries to the builder as one record.
     *
     * Entries move to a new line at the terminal edge, at the spec's per-line limit, or after an entry marked by brk().
     * A legend with no entries writes the heading only when LegendSpec::keepHeadingOn is set.
     */
    SHOW_ENGINE void finish();

private:
    struct Entry
    {
        std::string code;
        StyledText description;
        bool breakAfter = false;        ///< Set by brk(): no further entry shares this one's output line.
    };

    /// @brief The columns the widest code takes, wrapping included.
    size_t widestCode() const;

    /// @brief The heading and entries broken into lines that start at @p indent.
    std::vector<StyledText> layOut(size_t indent) const;

    /// @brief One entry as code and description, with the code padded to @p codeWidth when codes are aligned.
    StyledText renderEntry(const Entry& entry, size_t codeWidth) const;

    Builder& out;                       ///< Where finish() writes the rendered legend.
    std::string title;                  ///< The heading, trimmed of trailing spaces when written.
    LegendSpec layout;                  ///< Code wrapping, separator and line-breaking rules.
    std::vector<Entry> entries;         ///< The pairs added so far, in order.
};
}

#endif // SHOW_LEGEND_H
