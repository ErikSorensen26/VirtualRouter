/**
 * @file ShowSpecs.hpp
 * @brief Layout specs for columns, tables, sections, key/value blocks and legends.
 * @ingroup SHOW
 */

#ifndef SHOW_SPECS_HPP
#define SHOW_SPECS_HPP

#include <cstdint>

#include "ShowText.hpp"

namespace show::formatter
{
/// @brief A width that is a fixed column count, the terminal width, or the width of the last table.
struct Width
{
    enum class Kind : uint8_t { FIXED, TERMINAL, TABLE };

    Kind kind = Kind::FIXED;
    size_t columns = 0;

    template <std::integral T>
    constexpr Width(T count) noexcept
        : columns(count < T{} ? 0 : static_cast<size_t>(count))
    {}

    constexpr explicit Width(Kind source) noexcept
        : kind(source)
    {}
};

/// @brief An optional column count in 16 bits; UINT16_MAX means unset and larger counts are clamped below it.
struct Width16
{
    uint16_t raw = UINT16_MAX;

    constexpr Width16() noexcept = default;
    constexpr Width16(size_t columns) noexcept : raw(static_cast<uint16_t>(columns < UINT16_MAX ? columns : UINT16_MAX - 1)) {}

    constexpr explicit operator bool() const noexcept { return raw != UINT16_MAX; }
    constexpr size_t operator*() const noexcept { return raw; }
    constexpr size_t value_or(size_t fallback) const noexcept { return raw != UINT16_MAX ? raw : fallback; }
};

/// @brief One table column's layout; the chained setters return a modified copy, so a spec can be a constexpr constant.
struct ColSpec
{
    std::string_view jsonKey;
    Width16 fixedWidth;
    Width16 maxWidth;
    Width16 gapWidth;
    uint16_t minWidth = 0;
    uint16_t contIndent = 0;
    Align cellAlign = Align::LEFT;
    std::optional<Align> headAlign;
    VAlign headVAlign = VAlign::TOP;
    Overflow overflow = Overflow::SPILL;
    bool countHeader = true;

    constexpr ColSpec left() const { return with(&ColSpec::cellAlign, Align::LEFT); }
    constexpr ColSpec right() const { return with(&ColSpec::cellAlign, Align::RIGHT); }
    constexpr ColSpec center() const { return with(&ColSpec::cellAlign, Align::CENTER); }
    constexpr ColSpec hleft() const { return with(&ColSpec::headAlign, std::optional(Align::LEFT)); }
    constexpr ColSpec hright() const { return with(&ColSpec::headAlign, std::optional(Align::RIGHT)); }
    constexpr ColSpec hcenter() const { return with(&ColSpec::headAlign, std::optional(Align::CENTER)); }
    constexpr ColSpec hbottom() const { return with(&ColSpec::headVAlign, VAlign::BOTTOM); }
    constexpr ColSpec w(size_t columns) const { return with(&ColSpec::fixedWidth, Width16(columns)); }
    constexpr ColSpec min(size_t columns) const { return with(&ColSpec::minWidth, static_cast<uint16_t>(columns)); }
    constexpr ColSpec max(size_t columns) const { return with(&ColSpec::maxWidth, Width16(columns)); }
    constexpr ColSpec gap(size_t columns) const { return with(&ColSpec::gapWidth, Width16(columns)); }
    constexpr ColSpec cont(size_t columns) const { return with(&ColSpec::contIndent, static_cast<uint16_t>(columns)); }
    constexpr ColSpec wrap() const { return with(&ColSpec::overflow, Overflow::WRAP); }
    constexpr ColSpec truncate() const { return with(&ColSpec::overflow, Overflow::TRUNCATE); }
    constexpr ColSpec ellipsis() const { return with(&ColSpec::overflow, Overflow::ELLIPSIS); }
    constexpr ColSpec spill() const { return with(&ColSpec::overflow, Overflow::SPILL); }
    constexpr ColSpec headerCounts(bool counts) const { return with(&ColSpec::countHeader, counts); }
    constexpr ColSpec key(std::string_view name) const { return with(&ColSpec::jsonKey, name); }
private:
    template <class F, class V>
    constexpr ColSpec with(F ColSpec::*field, V value) const
    {
        ColSpec copy = *this;
        copy.*field = value;
        return copy;
    }
};

/// @brief A table's layout: gaps, header and separator style, and whether it shrinks to fit the terminal; setters copy like ColSpec's.
struct TableSpec
{
    std::string_view sepJoint;
    std::string_view jsonKey;
    uint16_t gapWidth = 1;
    uint16_t prefixWidth = 0;
    uint16_t suffixGapWidth = 1;
    char sepFill = '-';
    char sepGapFill = ' ';
    bool headerOverPrefixOn = false;
    bool showHeader = true;
    bool headerIfEmpty = true;
    bool sepOn = false;
    bool fitOn = true;

    constexpr TableSpec gap(size_t columns) const { return with(&TableSpec::gapWidth, static_cast<uint16_t>(columns)); }
    constexpr TableSpec prefix(size_t columns) const { return with(&TableSpec::prefixWidth, static_cast<uint16_t>(columns)); }
    constexpr TableSpec headerOverPrefix() const { return with(&TableSpec::headerOverPrefixOn, true); }
    constexpr TableSpec noHeader() const { return with(&TableSpec::showHeader, false); }
    constexpr TableSpec headerWhenEmpty(bool shown) const { return with(&TableSpec::headerIfEmpty, shown); }
    constexpr TableSpec sepDash(char fill = '-') const { return sepCustom(fill, "", ' '); }
    constexpr TableSpec sepPlus(char fill = '-', std::string_view joint = "+") const { return sepCustom(fill, joint, fill); }
    constexpr TableSpec fit(bool enabled) const { return with(&TableSpec::fitOn, enabled); }
    constexpr TableSpec suffixGap(size_t columns) const { return with(&TableSpec::suffixGapWidth, static_cast<uint16_t>(columns)); }
    constexpr TableSpec key(std::string_view name) const { return with(&TableSpec::jsonKey, name); }

    constexpr TableSpec sepCustom(char fill, std::string_view joint, char gapFill) const
    {
        TableSpec copy = *this;
        copy.sepOn = true;
        copy.sepFill = fill;
        copy.sepJoint = joint;
        copy.sepGapFill = gapFill;
        return copy;
    }

private:
    template <class F, class V>
    constexpr TableSpec with(F TableSpec::*field, V value) const
    {
        TableSpec copy = *this;
        copy.*field = value;
        return copy;
    }
};

/// @brief A section's layout: indent, blank lines around it, and what to print when it has no content; setters copy like ColSpec's.
struct SectSpec
{
    std::string_view emptyMessage;
    std::string_view jsonKey;
    uint16_t indentWidth = 2;
    OnEmpty emptyMode = OnEmpty::KEEP;
    bool blankBeforeOn = false;
    bool blankAfterOn = false;

    constexpr SectSpec indent(size_t columns) const { return with(&SectSpec::indentWidth, static_cast<uint16_t>(columns)); }
    constexpr SectSpec blankBefore() const { return with(&SectSpec::blankBeforeOn, true); }
    constexpr SectSpec blankAfter() const { return with(&SectSpec::blankAfterOn, true); }
    constexpr SectSpec onEmptyKeep() const { return with(&SectSpec::emptyMode, OnEmpty::KEEP); }
    constexpr SectSpec onEmptyDrop() const { return with(&SectSpec::emptyMode, OnEmpty::DROP); }
    constexpr SectSpec key(std::string_view name) const { return with(&SectSpec::jsonKey, name); }

    constexpr SectSpec onEmpty(std::string_view message) const
    {
        SectSpec copy = with(&SectSpec::emptyMode, OnEmpty::MESSAGE);
        copy.emptyMessage = message;
        return copy;
    }

private:
    template <class F, class V>
    constexpr SectSpec with(F SectSpec::*field, V value) const
    {
        SectSpec copy = *this;
        copy.*field = value;
        return copy;
    }
};

/// @brief A key/value block's layout: where values start, the minimum key width and the gap after the key.
struct KvSpec
{
    uint16_t valueColumn = 0;
    uint16_t keyMinWidth = 0;
    uint16_t gapWidth = 1;
    bool sepFirstOn = false;

    constexpr KvSpec valueCol(size_t column) const { return with(&KvSpec::valueColumn, static_cast<uint16_t>(column)); }
    constexpr KvSpec keyWidth(size_t columns) const { return with(&KvSpec::keyMinWidth, static_cast<uint16_t>(columns)); }
    constexpr KvSpec gap(size_t columns) const { return with(&KvSpec::gapWidth, static_cast<uint16_t>(columns)); }
    constexpr KvSpec sepFirst() const { return with(&KvSpec::sepFirstOn, true); }

private:
    template <class F, class V>
    constexpr KvSpec with(F KvSpec::*field, V value) const
    {
        KvSpec copy = *this;
        copy.*field = value;
        return copy;
    }
};

/// @brief A legend's layout: code wrapping, the code/description separator, and inline versus one-per-line entries.
struct LegendSpec
{
    std::string_view separator = " - ";
    std::string_view codeOpen;
    std::string_view codeClose;
    std::string_view joiner = ", ";
    bool inlineOn = false;
    size_t perLineCount = 0;
    std::optional<size_t> contIndent;
    bool headingAloneOn = false;
    bool alignCodesOn = false;
    bool trailingJoinerOn = false;
    bool keepHeadingOn = false;

    constexpr LegendSpec sep(std::string_view text) const { return with(&LegendSpec::separator, text); }
    constexpr LegendSpec vertical() const { return with(&LegendSpec::inlineOn, false); }
    constexpr LegendSpec perLine(size_t count) const { return with(&LegendSpec::perLineCount, count); }
    constexpr LegendSpec cont(size_t columns) const { return with(&LegendSpec::contIndent, std::optional(columns)); }
    constexpr LegendSpec headingAlone() const { return with(&LegendSpec::headingAloneOn, true); }
    constexpr LegendSpec alignCodes() const { return with(&LegendSpec::alignCodesOn, true); }
    constexpr LegendSpec trailingJoiner() const { return with(&LegendSpec::trailingJoinerOn, true); }
    constexpr LegendSpec keepHeadingIfEmpty() const { return with(&LegendSpec::keepHeadingOn, true); }

    constexpr LegendSpec wrapCode(std::string_view open, std::string_view close) const
    {
        LegendSpec copy = with(&LegendSpec::codeOpen, open);
        copy.codeClose = close;
        return copy;
    }

    constexpr LegendSpec inlined(std::string_view between = ", ") const
    {
        LegendSpec copy = with(&LegendSpec::inlineOn, true);
        copy.joiner = between;
        return copy;
    }

private:
    template <class F, class V>
    constexpr LegendSpec with(F LegendSpec::*field, V value) const
    {
        LegendSpec copy = *this;
        copy.*field = value;
        return copy;
    }
};
}

#endif // SHOW_SPECS_HPP
