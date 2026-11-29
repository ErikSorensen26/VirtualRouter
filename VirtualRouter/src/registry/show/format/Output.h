/**
 * @file Output.h
 * @brief The finished lines of a show, and where a render hands them as they become final.
 * @ingroup SHOW
 */

#ifndef SHOW_OUTPUT_H
#define SHOW_OUTPUT_H

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "registry/show/format/Text.hpp"

namespace show::formatter
{
/**
 * @brief One rendered output line, as a view into the Output that holds it.
 *
 * A wrapped composition or a multi-line raw block produces several lines that share one @c record, so a consumer can
 * tell which lines belong together (JSON list elements, say) without re-parsing the text. The view is valid for as
 * long as its Output is, and is not changed by adding lines to a Builder.
 */
struct Line
{
    std::string_view text;              ///< The line's text, with the current indent already applied.
    uint32_t record = 0;                ///< The logical record this line belongs to; continuation lines share it.
    bool raw = false;                   ///< True for lines emitted through raw(), which keep their trailing spaces.
    std::span<const StyleRun> styles;   ///< Style runs over @c text, as half-open byte ranges.

    /**
     * @brief Splits the line into maximal runs of one style, unstyled gaps included.
     * @return At least one segment; adjacent runs of equal style are merged, and unstyled text between runs is reported.
     */
    std::vector<Segment> segments() const;

    /// @brief segments() appended to @p out, which spares a caller that gathers many lines a vector per line.
    void appendSegments(std::vector<Segment>& out) const;
};

/// @brief Rendering constraints for one show.
struct Options
{
    size_t width = 80;                  ///< Terminal width tables fit into; 0 means unknown.
};

/**
 * @brief The finished lines of one show, as plain text or as styled segments.
 *
 * Every line is kept in one text buffer, each followed by its newline, and every style run in one run pool, so a
 * show of thousands of lines is three allocations and not thousands.
 */
struct Output
{
    /// @brief Where one line lives in the buffer and the pool.
    struct Record
    {
        uint32_t offset = 0, length = 0;        ///< The line's text, without its newline, as a range of @c text.
        uint32_t record = 0;                    ///< The logical record the line belongs to.
        uint32_t runOffset = 0, runCount = 0;   ///< Its style runs, as a range of @c runs.
        bool raw = false;
    };

    std::string text;                   ///< Every line's text, each followed by '\n'.
    std::vector<StyleRun> runs;         ///< Every line's style runs.
    std::vector<Record> records;        ///< Every line, in emission order.

    /// @brief The @p index th line.
    Line line(size_t index) const;

    /// @brief All lines joined with a newline after each, including the last.
    std::string str() const { return text; }

    /// @brief The segments of every line, each followed by an unstyled newline segment.
    std::vector<Segment> segments() const;

    /// @brief Adds lines [@p first, @p first + @p count) of @p from after the lines here.
    void append(const Output& from, size_t first, size_t count);

    /// @brief Forgets the first @p count lines, which a sink has taken.
    void dropFront(size_t count);

    /// @brief Forgets every line, keeping the buffers' capacity.
    void clear() noexcept
    {
        text.clear();
        runs.clear();
        records.clear();
    }
};

/// @brief Takes lines from a Builder as they become final, so a long show never has to hold all of its output.
class LineSink
{
public:
    virtual ~LineSink() = default;

    /// @brief The first @p count lines of @p finished are final; they are not shown again once this returns.
    virtual void take(const Output& finished, size_t count) = 0;
};
}

#endif // SHOW_OUTPUT_H
