/**
 * @file LineBuilder.h
 * @brief Collects one show's lines, wrapping, indenting and aligning them.
 * @ingroup SHOW
 */

#ifndef SHOW_LINE_BUILDER_H
#define SHOW_LINE_BUILDER_H

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "registry/show/format/Output.h"
#include "registry/show/format/Specs.hpp"

namespace show::formatter
{
/// @brief What sectionBegin() saved so sectionEnd() can restore the indent and sink position.
struct SectionState
{
    SectSpec spec;                      ///< The section's layout, whose empty-mode and blank rules sectionEnd() applies.
    size_t mark = 0;                    ///< Sink position before the heading, where a dropped section truncates back to.
    size_t bodyMark = 0;                ///< Sink position after the heading, so an empty body can be detected.
    size_t savedIndent = 0;             ///< Indent before the section added its own; restored by sectionEnd().
};

/**
 * @brief Collects one show's output line by line, wrapping, indenting and aligning it as it goes.
 * @ingroup SHOW
 *
 * Everything goes in through the emit helpers below and comes out of finish(), or through the
 * LineSink as lines become final when one is set; nothing is written to the terminal directly. Indentation and key/value blocks nest in strict stack order, so each Push must be matched
 * by its Pop before the next sibling begins: a kv block cannot span an indent change.
 *
 * Key/value blocks are held back until kvBlockEnd() so the keys at each indent level can be padded to the widest one;
 * a Table measures its own columns and, unless it is streaming, writes its rows only when it flushes. Not thread-safe; one Builder renders one
 * show.
 */
class Builder
{
public:
    /// @brief A builder that lays out for @p options; its width is what tables and separators size themselves to.
    explicit Builder(Options options = {}) : opts(options) {}

    SHOW_ENGINE ~Builder();
    Builder(const Builder&) = delete;
    Builder& operator=(const Builder&) = delete;

    /// @brief The constraints the builder was constructed with.
    const Options& options() const noexcept { return opts; }

    /// @brief Columns of indentation prefixed to every line emitted now.
    size_t indent() const noexcept { return indentWidth; }

    /// @brief Columns left on a line after the current indent; 0 when the terminal width is unknown.
    size_t avail() const noexcept;

    /**
     * @brief Emits one logical line, keeping any newlines it contains as continuation lines.
     *
     * The text is not wrapped to the terminal; only its own newlines break it.
     * @param content The text, plus the extra indent its continuation lines take beyond the current indent.
     */
    SHOW_ENGINE void line(Composition content);

    /**
     * @brief Emits prose word-wrapped to the width left after the current indent.
     * @param content The text; its hang is the extra indent every line but the first takes.
     */
    SHOW_ENGINE void prose(Composition content);

    /// @brief Emits @p count empty records, that is @p count blank lines.
    SHOW_ENGINE void blank(size_t count = 1);

    /**
     * @brief Emits a rule made of @p pattern repeated to the requested width.
     * @param pattern Text to repeat; a partial copy closes the last gap when it does not divide the width.
     * @param width Columns to fill, or TERMINAL for the remaining width and TABLE for the last table's width.
     */
    SHOW_ENGINE void separator(std::string_view pattern, Width width);

    /**
     * @brief Emits preformatted text: its lines are not wrapped, and their trailing spaces are kept.
     * @param text The lines; one trailing newline is dropped instead of producing an empty last line.
     * @param indented Whether the current indent is prefixed to each line.
     */
    SHOW_ENGINE void raw(std::string_view text, bool indented);

    /**
     * @brief Adds one key/value entry, aligned once the enclosing kv block closes.
     *
     * Outside a kv block the entry is written immediately, left at the current indent with no key alignment, and the
     * KvSpec rules never apply to it.
     * @param key The text on the left, measured for the alignment.
     * @param separator The text between key and value, placed after the padded key (or before it, for KvSpec::sepFirst).
     * @param value The text on the right; wrapped continuations align under it, and an empty value writes key and
     *        separator alone.
     */
    SHOW_ENGINE void kv(std::string_view key, std::string_view separator, Composition value);

    /// @brief Shifts the indent by @p columns, or to it when @p absolute; returns the prior value for indentPop().
    size_t indentPush(size_t columns, bool absolute) noexcept;

    /// @brief Restores the indent to a value indentPush() returned.
    void indentPop(size_t saved) noexcept { indentWidth = saved; }

    /**
     * @brief Opens a section: an optional blank line, the heading, then @c spec.indentWidth more indent for the body.
     * @param spec The section's layout; its empty-mode and blank-after rules are applied by sectionEnd().
     * @param heading The heading line, written at the current indent; unset when the section has none.
     * @return The state to hand to sectionEnd().
     */
    SHOW_ENGINE SectionState sectionBegin(const SectSpec& spec, std::optional<Composition> heading);

    /**
     * @brief Closes a section, applying its empty-body rule and any trailing blank line.
     *
     * A body that emitted nothing is discarded together with the heading, replaced by the spec's message, or left
     * alone, per @c SectSpec::emptyMode.
     * @param state The value sectionBegin() returned for this section.
     */
    SHOW_ENGINE void sectionEnd(const SectionState& state);

    /**
     * @brief Opens a key/value block: kv() entries are held back until the block closes.
     * @param spec Where values start, the minimum key width and the gap after the key.
     */
    SHOW_ENGINE void kvBlockBegin(const KvSpec& spec);

    /// @brief Writes the held-back entries, padding keys at each indent to the widest one; a block must be open.
    SHOW_ENGINE void kvBlockEnd();

    /**
     * @brief Appends one line, or queues it when a kv block is open.
     * @param text The line; trailing spaces are stripped unless @p isRaw.
     * @param isRaw Keeps the line byte for byte, without stripping its trailing spaces.
     * @param newRecord Whether the line starts a new record rather than continuing the previous one.
     */
    SHOW_ENGINE void emit(const StyledText& text, bool isRaw, bool newRecord);

    /**
     * @brief Appends several lines as one record.
     * @param texts The lines, in order; the first starts the record and the rest continue it.
     * @param isRaw Whether each line is emitted raw, as in emit().
     */
    SHOW_ENGINE void emitRecord(std::vector<StyledText> texts, bool isRaw = false);

    /// @brief Makes room for @p count more finished lines of at most @p bytes bytes in all, so a table that knows its size grows the sink once.
    void reserve(size_t count, size_t bytes);

    /**
     * @brief Whether writeLine() can be used: no key/value block is open.
     *
     * A line written directly skips the generic emit(), which has to honour such a block.
     *
     * @return True if writeLine() may be used.
     */
    bool direct() const noexcept { return kvBlocks.empty(); }

    /**
     * @brief Writes one finished, non-raw line of @p length bytes straight into the output and starts a new record for it.
     *
     * @param length Bytes of text, before trailing spaces are dropped.
     * @param fill   Called with a pointer to those bytes, to write them; it may leave spaces at the end, which are dropped.
     * @return The offset of the line in the output text, which a caller adding style runs relates them to.
     */
    template <typename F>
    size_t writeLine(size_t length, F&& fill)
    {
        const size_t offset = built.text.size();
        built.text.resize_and_overwrite(offset + length, [&](char* data, size_t) {
            fill(data + offset);
            return offset + length;
        });
        size_t end = built.text.size();
        while (end > offset && built.text[end - 1] == ' ') --end;
        built.text.resize(end);
        built.text.push_back('\n');

        Output::Record rec;
        rec.offset = static_cast<uint32_t>(offset);
        rec.length = static_cast<uint32_t>(end - offset);
        rec.record = ++record;
        rec.runOffset = static_cast<uint32_t>(built.runs.size());
        built.records.push_back(rec);
        return offset;
    }

    /// @brief Records the total width of the last table written, for a separator that fills it.
    void setLastTableWidth(size_t width) noexcept { tableWidth = width; }

    /// @brief Hands finished lines to @p sink as they become final, @p chunk at a time at least; null to collect them all for finish().
    void setSink(LineSink* sink, size_t chunk = 128) noexcept
    {
        lineSink = sink;
        sinkChunk = chunk ? chunk : 1;
    }

    /**
     * @brief Hands the sink every line that can no longer be taken back.
     *
     * A line can still be taken back while a section whose body is empty so far is open (it is dropped with its heading),
     * and while a key/value block is open (its entries are held until it closes); nothing from there on is handed out.
     * Does nothing without a sink.
     *
     * @param force Hand out whatever is final even when it is less than a chunk.
     */
    SHOW_ENGINE void flushFinished(bool force = false);

    /**
     * @brief Ends the show and takes the collected lines out, leaving the builder empty.
     *
     * Every kv block must be closed first.
     * @return The rendered lines in emission order; with a sink set they have all gone to it and the result is empty.
     */
    SHOW_ENGINE Output finish();

private:
    /// @brief A line waiting in an open kv block, kept as-is until the block's key widths are known.
    struct PendingLine
    {
        StyledText text;
        bool raw = false;
        bool newRecord = true;
    };

    /// @brief A key/value entry waiting in an open kv block.
    struct PendingKeyValue
    {
        size_t indent = 0;              ///< Indent in effect when the entry was added; keys align per level.
        std::string key;
        std::string separator;
        StyledText value;
    };

    using Pending = std::variant<PendingLine, PendingKeyValue>;

    /// @brief The entries of one open kv block, with the spec they will be written under.
    struct KvBlock
    {
        KvSpec spec;
        std::vector<Pending> items;
    };

    /// @brief Emits @p text as one record, indenting every line but the first to @p continuationColumn.
    SHOW_ENGINE void emitContinued(StyledText text, size_t continuationColumn);

    /// @brief Appends @p text to the finished lines as one line.
    void appendLine(const StyledText& text, bool isRaw, bool newRecord);

    /// @brief The columns entry @p entry's key is padded to under @p spec, given the widest key per indent level.
    static size_t keyColumnsOf(const KvSpec& spec, const std::vector<std::pair<size_t, size_t>>& widest, const PendingKeyValue& entry);

    /// @brief Writes one key/value entry with its key padded to @p keyColumns, separator before or after it.
    SHOW_ENGINE void writeKv(const PendingKeyValue& entry, bool sepFirst, size_t keyColumns);

    /// @brief The widest key-plus-separator width of @p block, per indent level, as (indent, width) pairs.
    SHOW_ENGINE static std::vector<std::pair<size_t, size_t>> widestKeys(const KvBlock& block);

    /// @brief Entries currently held: the open block's items, or the emitted lines when no block is open.
    size_t sinkSize() const noexcept;

    /// @brief Drops entries down to @p size in the current sink, undoing a section that turned out empty.
    void sinkTruncate(size_t size);

    /// @brief A section that has begun and not ended; where it can still be dropped back to.
    struct OpenSection
    {
        size_t mark = 0;                ///< Absolute line count before its heading.
        size_t bodyMark = 0;            ///< Absolute line count after its heading: while the count is still this, the body is empty.
    };

    Options opts;
    Output built;                       ///< Finished lines, in emission order; finish() takes them out.
    LineSink* lineSink = nullptr;       ///< Where finished lines go as they become final, when set.
    size_t sinkChunk = 128;             ///< Fewest lines handed over at a time, except at the end.
    size_t handedOver = 0;              ///< Lines already given to the sink; positions in the output count from the start of the show.
    std::vector<OpenSection> openSections; ///< Sections between sectionBegin() and sectionEnd(), outermost first.
    std::vector<KvBlock> kvBlocks;      ///< Open key/value blocks, innermost last.
    size_t indentWidth = 0;             ///< Indent prefixed to every emitted line.
    size_t tableWidth = 0;              ///< Width of the last table written, for Width::TABLE separators.
    uint32_t record = 0;                ///< Record index assigned to the next new record.
};
}

#endif // SHOW_LINE_BUILDER_H
