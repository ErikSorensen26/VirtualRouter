/**
 * @file Text.hpp
 * @brief Styled text and the width, alignment and wrapping helpers the show layout engine builds on.
 * @ingroup SHOW
 */

#ifndef SHOW_TEXT_HPP
#define SHOW_TEXT_HPP

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cli/terminal/Style.hpp"

// ENGINE MACROS

#ifndef SHOW_ASSERT
#define SHOW_ASSERT(cond, msg) assert((cond) && msg)
#endif

#ifndef SHOW_ENGINE
#define SHOW_ENGINE __attribute__((noinline, cold))
#endif

namespace show::formatter
{
/// @brief How content narrower than its field is positioned within it.
enum class Align : uint8_t
{
    LEFT,   ///< Flush against the field's start; padding trails.
    RIGHT,  ///< Flush against the field's end; padding leads.
    CENTER  ///< Centered, with any odd column of padding trailing.
};

/// @brief Where a multi-line header sits relative to a column whose own header is shorter.
enum class VAlign : uint8_t
{
    TOP,    ///< The header's own lines come first; shorter headers leave blank lines below.
    BOTTOM  ///< The header's own lines come last; shorter headers leave blank lines above.
};

/// @brief What a table cell does when its content is wider than the column.
enum class Overflow : uint8_t
{
    SPILL,    ///< Left as is; the column widens to fit instead of narrowing the content.
    WRAP,     ///< Broken into more lines of the row, at a word boundary where one exists.
    TRUNCATE, ///< Cut to the column width with nothing added.
    ELLIPSIS  ///< Cut to the column width minus three characters, with "..." appended.
};

/// @brief What a section writes when nothing was emitted inside it.
enum class OnEmpty : uint8_t
{
    KEEP,    ///< Writes nothing extra; an empty section simply has no body.
    DROP,    ///< Discards the section's heading as well, as if it had never been opened.
    MESSAGE  ///< Writes the section's configured placeholder text in place of a body.
};

/// @brief A half-open byte range of a StyledText drawn in one style.
struct StyleRun
{
    size_t begin = 0;
    size_t end = 0;
    cli::Style style;
};

/// @brief A view of rendered text with the style it is drawn in; borrows the buffer it was cut from.
struct Segment
{
    std::string_view text;
    cli::Style style;
};

/// @brief A byte range of a string, as an offset and a length.
struct TextRange
{
    size_t begin = 0;
    size_t length = 0;
};

/// @brief @p text without its trailing spaces.
inline std::string_view trimRight(std::string_view text) noexcept
{
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

/// @brief @p text without its leading and trailing spaces.
inline std::string_view trimSpaces(std::string_view text) noexcept
{
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    return trimRight(text);
}

/// @brief The byte range of each newline-separated line of @p text; always at least one, and the last may be empty.
inline std::vector<TextRange> lineRanges(std::string_view text)
{
    std::vector<TextRange> ranges;
    size_t begin = 0;
    for (size_t newline = text.find('\n'); newline != std::string_view::npos; newline = text.find('\n', begin))
    {
        ranges.push_back({begin, newline - begin});
        begin = newline + 1;
    }
    ranges.push_back({begin, text.size() - begin});
    return ranges;
}

/// @brief Columns of padding to put before content of @p contentWidth so it sits per @p align in a field of @p fieldWidth; 0 when it does not fit.
inline size_t alignOffset(size_t contentWidth, size_t fieldWidth, Align align) noexcept
{
    if (contentWidth >= fieldWidth) return 0;
    const size_t fill = fieldWidth - contentWidth;
    switch (align)
    {
        case Align::LEFT: return 0;
        case Align::RIGHT: return fill;
        case Align::CENTER: return fill / 2;
    }
    return 0;
}

/// @brief Where to break @p rest (longer than @p limit): at the last space within the limit, else mid-word if @p breakWords, else at the next space.
inline size_t wrapBreak(std::string_view rest, size_t limit, bool breakWords)
{
    size_t split = std::string_view::npos;
    if (rest[limit] == ' ') split = limit;
    else split = rest.substr(0, limit).find_last_of(' ');

    if (split != std::string_view::npos && !trimRight(rest.substr(0, split)).empty()) return split;
    if (breakWords) return std::max<size_t>(limit, 1);
    return rest.find(' ', std::max<size_t>(limit, 1));
}

/// @brief Splits @p text into lines of @p firstWidth then @p restWidth columns; a width of 0 means no wrapping, and spaces at a break are dropped.
inline std::vector<TextRange> wordWrap(std::string_view text, size_t firstWidth, size_t restWidth, bool breakWords)
{
    std::vector<TextRange> ranges;
    size_t position = 0;
    size_t limit = firstWidth;
    while (true)
    {
        const std::string_view rest = text.substr(position);
        if (limit == 0 || rest.size() <= limit)
        {
            ranges.push_back({position, rest.size()});
            return ranges;
        }

        const size_t split = wrapBreak(rest, limit, breakWords);
        if (split == std::string_view::npos)
        {
            ranges.push_back({position, rest.size()});
            return ranges;
        }

        ranges.push_back({position, trimRight(rest.substr(0, split)).size()});
        position += split;
        while (position < text.size() && text[position] == ' ') ++position;
        if (position >= text.size()) return ranges;
        limit = restWidth;
    }
}

/// @brief @p pattern repeated and cut to exactly @p width characters.
inline std::string repeatToWidth(std::string_view pattern, size_t width)
{
    std::string repeated;
    if (pattern.empty()) return repeated;
    while (repeated.size() + pattern.size() <= width) repeated.append(pattern);
    repeated.append(pattern.substr(0, width - repeated.size()));
    return repeated;
}

/**
 * @brief A string with style runs over byte ranges, so output can be colored without embedding escape codes.
 * @ingroup SHOW
 *
 * Width is the byte count, so the text must be single-byte characters. Operations that change the string keep the runs
 * aligned with it.
 */
class StyledText
{
public:
    StyledText() = default;
    explicit StyledText(std::string_view text) : content(text) {}
    StyledText(const StyledText&) = default;
    StyledText(StyledText&&) noexcept = default;
    StyledText& operator=(const StyledText&) = default;
    StyledText& operator=(StyledText&&) noexcept = default;

    /// @brief Defaulted; declared out-of-line like the other special members above rather than inline in the class body.
    ~StyledText();

    /// @brief Unstyled text of @p count spaces, for padding.
    static StyledText spaces(size_t count) { return StyledText(std::string(count, ' ')); }

    /// @brief The plain text, with no style information.
    const std::string& text() const noexcept { return content; }

    /// @brief The style runs, in the order applyStyle() and append() have added them.
    const std::vector<StyleRun>& runs() const noexcept { return styleRuns; }

    /// @brief Byte length of the text; columns on screen only when it is single-byte characters, per the class note.
    size_t width() const noexcept { return content.size(); }

    /// @brief True when the text is empty, whatever style runs it may carry.
    bool empty() const noexcept { return content.empty(); }

    /// @brief Appends plain, unstyled text.
    void append(std::string_view text) { content.append(text); }

    /// @brief Appends @p count copies of @p fill, unstyled.
    void append(size_t count, char fill) { content.append(count, fill); }

    /// @brief Appends another StyledText, shifting its style runs to follow what is already here.
    void append(const StyledText& other)
    {
        append(std::string_view(other.content), std::span<const StyleRun>(other.styleRuns));
    }

    /// @brief Appends @p text and style runs whose offsets are relative to it, shifting them to follow what is already here.
    void append(std::string_view text, std::span<const StyleRun> runs)
    {
        const size_t offset = content.size();
        content.append(text);
        for (const StyleRun& run : runs)
            styleRuns.push_back({run.begin + offset, run.end + offset, run.style});
    }

    /// @brief Adds one style run over text that is already here.
    void addRun(const StyleRun& run) { styleRuns.push_back(run); }

    /// @brief Empties the text and its runs but keeps their capacity, so a scratch value can be reused without allocating.
    void clear() noexcept
    {
        content.clear();
        styleRuns.clear();
    }

    /// @brief Reserves room for @p bytes of text.
    void reserve(size_t bytes) { content.reserve(bytes); }

    /// @brief Direct access to the plain text, for a caller that writes into it and keeps the style runs valid itself.
    std::string& buffer() noexcept { return content; }

    /// @brief Appends @p other padded to @p fieldWidth per @p align; returns the width written.
    size_t appendAligned(const StyledText& other, size_t fieldWidth, Align align)
    {
        const size_t left = alignOffset(other.width(), fieldWidth, align);
        append(left, ' ');
        append(other);
        if (other.width() < fieldWidth)
            append(fieldWidth - other.width() - left, ' ');
        return std::max(other.width(), fieldWidth);
    }

    /// @brief Pads with spaces until the text reaches @p column bytes; does nothing if it is already that long or longer.
    void padTo(size_t column)
    {
        if (content.size() < column)
            content.append(column - content.size(), ' ');
    }

    /// @brief Styles every byte from @p from on that no earlier run already styles.
    void applyStyle(size_t from, const cli::Style& style)
    {
        // The usual case: every run ends before @p from, so the new run is simply the tail and nothing is rebuilt.
        const bool clear = std::ranges::all_of(styleRuns, [from](const StyleRun& run) { return run.end <= from; });
        if (clear)
        {
            if (from < content.size()) styleRuns.push_back({from, content.size(), style});
            return;
        }

        std::vector<StyleRun> merged;
        size_t cursor = from;
        for (const StyleRun& run : styleRuns)
        {
            if (run.end <= from)
            {
                merged.push_back(run);
                continue;
            }
            if (run.begin > cursor)
                merged.push_back({cursor, run.begin, style});
            merged.push_back(run);
            cursor = std::max(cursor, run.end);
        }
        if (cursor < content.size()) merged.push_back({cursor, content.size(), style});
        styleRuns = std::move(merged);
    }

    /// @brief Trims trailing spaces, dropping or shrinking any style run that only covered them.
    void rstrip()
    {
        content.resize(trimRight(content).size());
        std::erase_if(styleRuns, [this](const StyleRun& run) { return run.begin >= content.size(); });
        for (StyleRun& run : styleRuns)
            run.end = std::min(run.end, content.size());
    }

    /// @brief The part from @p begin for @p length bytes, with the runs clipped and shifted to match.
    StyledText slice(size_t begin, size_t length) const
    {
        StyledText part(std::string_view(content).substr(begin, length));
        const size_t end = begin + part.width();
        for (const StyleRun& run : styleRuns)
        {
            const size_t from = std::max(run.begin, begin);
            const size_t to = std::min(run.end, end);
            if (from < to) part.styleRuns.push_back({from - begin, to - begin, run.style});
        }
        return part;
    }

    /// @brief Splits on '\n' into one StyledText per line, each with its own clipped and shifted style runs.
    std::vector<StyledText> splitLines() const
    {
        std::vector<StyledText> parts;
        for (const TextRange range : lineRanges(content))
            parts.push_back(slice(range.begin, range.length));
        return parts;
    }

private:
    std::string content;                ///< The plain text.
    std::vector<StyleRun> styleRuns;     ///< Style runs over @c content, in no particular order.
};

/// @brief Pads @p line with spaces up to column @p target and moves @p cursor there; past it, writes one space so cells never touch.
inline void advanceTo(StyledText& line, size_t& cursor, size_t target)
{
    if (cursor < target)
    {
        line.append(target - cursor, ' ');
        cursor = target;
    }
    else if (cursor > target && cursor > 0)
    {
        line.append(1, ' ');
        ++cursor;
    }
}

/// @brief @p text preceded by @p indent spaces.
inline StyledText withIndent(size_t indent, const StyledText& text)
{
    StyledText line;
    line.reserve(indent + text.width());
    line.append(indent, ' ');
    line.append(text);
    return line;
}

/// @brief A line of output plus how many columns its wrapped continuation lines are indented further; unset means none.
struct Composition
{
    StyledText text;
    std::optional<size_t> hang;
};
}

#endif // SHOW_TEXT_HPP
