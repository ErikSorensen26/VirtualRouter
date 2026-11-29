/**
 * @file Value.hpp
 * @brief What a show prop reads as: a Value or a flat column of texts, and their truth.
 * @ingroup SHOW
 */

#ifndef SHOW_VALUE_HPP
#define SHOW_VALUE_HPP

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "utils/text/ValueText.hpp"

namespace show
{
/**
 * @brief A prop's value as a format sees it.
 *
 * Either a piece of text, or, when @c isList is set, a list whose @c items are themselves Values (nested lists
 * come from props under more than one list parent). @c text is unused for a list.
 */
struct Value
{
    std::string text;
    std::vector<Value> items;
    bool isList = false;
};

/**
 * @brief A read-only view of a list of texts held as one buffer.
 * @ingroup SHOW
 *
 * A prop that is one value per row of a table is, for a show of thousands of rows, thousands of 64-byte Values each
 * holding a string of its own. Held flat it is the bytes and a few more per row, which is what a render reads. The
 * view points into whatever holds them: a Column, or a list of placeholders that holds no text at all.
 */
struct ColumnView
{
    uint8_t kind = 0;                ///< TEXT, or EMPTY for a column of placeholders.
    const std::byte* cells = nullptr; ///< Count native-endian uint32, where text i ends in @c arena.
    const char* arena = nullptr;     ///< Every text, one after the other.
    size_t count = 0;

    /// @brief Number of values.
    size_t size() const noexcept { return count; }

    static constexpr uint8_t TEXT = 0; ///< Kind of a column of texts.

    /// @brief Kind of a column of @c count empty texts that holds nothing, which is what the placeholders of a list are.
    static constexpr uint8_t EMPTY = 0xF0;

    /// @brief True when the values are texts, which is read with at().
    bool texts() const noexcept { return kind == TEXT; }

    /// @brief Text @p index of a column of texts; it begins where text index - 1 ends.
    [[gnu::always_inline]] std::string_view at(size_t index) const noexcept
    {
        uint32_t end, begin = 0;
        std::memcpy(&end, cells + index * sizeof end, sizeof end);
        if (index) std::memcpy(&begin, cells + (index - 1) * sizeof begin, sizeof begin);
        return std::string_view(arena + begin, end - begin);
    }

    /// @brief Value @p index as text; empty for the placeholders of a list.
    [[gnu::always_inline]] std::string_view text(size_t index) const noexcept
    {
        return kind == EMPTY ? std::string_view{} : at(index);
    }
};

/// @brief A list of texts that owns its buffer: what a fetch fills.
struct Column
{
    std::string arena;                 ///< Every text, one after the other.
    std::vector<uint32_t> ends;        ///< Where text i ends in @c arena; it begins where text i - 1 ends.
    size_t empties = 0;                ///< Instead of both: this many texts, each empty.

    /// @brief Adds a text.
    void push(std::string_view text)
    {
        arena.append(text);
        ends.push_back(static_cast<uint32_t>(arena.size()));
    }

    /// @brief A view of it, valid until it is added to.
    ColumnView view() const noexcept
    {
        if (empties) return ColumnView{ColumnView::EMPTY, nullptr, nullptr, empties};
        return ColumnView{ColumnView::TEXT, reinterpret_cast<const std::byte*>(ends.data()), arena.data(), ends.size()};
    }
};

/// @brief Where a fetch puts a list of texts: begin(n), n x push(), finish(); or cancel() to take back what was begun.
class ColumnSink
{
public:
    virtual ~ColumnSink() = default;
    virtual void begin(size_t count) = 0;

    /// @brief Makes the column @p count empty texts without storing them; false when this sink cannot, and nothing is done.
    virtual bool fillEmpty(size_t) { return false; }

    virtual bool push(std::string_view text) = 0;
    virtual void finish() = 0;
    virtual void cancel() = 0;
};

/// @brief A sink that fills a Column.
class OwnedColumnSink final : public ColumnSink
{
public:
    explicit OwnedColumnSink(Column& target) : column(target) {}
    void begin(size_t count) override { column.ends.reserve(count); }
    bool fillEmpty(size_t count) override { column.empties = count; return true; }
    bool push(std::string_view text) override { column.push(text); return true; }
    void finish() override {}
    void cancel() override { column = Column{}; }

private:
    Column& column;
};

/// @brief Where a fetch that can produce a flat column is to put it, set by the context for the duration of one fetch.
struct FlatTarget
{
    Value* root;            ///< The value the fetch fills; only a fill of this very value may go flat.
    ColumnSink* sink;
    bool used = false;      ///< The fetch went flat: @c sink holds the list and @c root has no items.
};

/// @brief The fetch in progress on this thread, if any.
inline FlatTarget*& flatSlot()
{
    static thread_local FlatTarget* current = nullptr;
    return current;
}

/// @brief The number @p text spells in full; nullopt for any other text.
std::optional<double> numberText(std::string_view text);

/// @brief True when a text that starts with @p first could spell a number.
inline bool startsLikeNumber(char first) noexcept
{
    return (first >= '0' && first <= '9') || first == '-' || first == '.' || first == 'i' || first == 'I' || first == 'n' || first == 'N';
}

/// @brief The truth of a plain text as `if` reads it: not empty, not "false", and not a number equal to zero.
inline bool truthyText(std::string_view text)
{
    if (text.empty() || text == "false") return false;

    // A nonzero digit starts a nonzero number or no number at all, and most other texts cannot be numbers: both are true.
    const char first = text.front();
    if ((first >= '1' && first <= '9') || !startsLikeNumber(first)) return true;

    const std::optional<double> spelled = numberText(text);
    return !spelled || *spelled != 0;
}

/// @brief The truth of a value as `if` reads it: a non-empty list, or a true text.
inline bool truthy(const Value& value)
{
    return value.isList ? !value.items.empty() : truthyText(value.text);
}

/// @brief truthy() of value @p index of a column, read in place.
inline bool truthyCell(const ColumnView& view, size_t index)
{
    return view.texts() && truthyText(view.at(index));
}

/// @brief True when @p out is the value the fetch in progress is filling and it may be filled flat.
inline FlatTarget* flatFor(const Value& out)
{
    FlatTarget* target = flatSlot();
    return target && target->root == &out && !target->used ? target : nullptr;
}

template <typename T>
inline constexpr bool isStringLike = std::is_convertible_v<const T&, std::string_view>;

inline void toValue(std::string v, Value& out) { out.text = std::move(v); }

inline void toValue(Value v, Value& out) { out = std::move(v); }

template <typename T>
void toValueList(std::vector<T> v, Value& out)
{
    out.isList = true;
    out.items.clear();
    out.items.reserve(v.size());
    for (T& item : v) toValue(std::move(item), out.items.emplace_back());
}

template <typename T>
void toValue(std::vector<T> v, Value& out)
{
    toValueList(std::move(v), out);
}

/**
 * @brief A list of texts a fetch is filling goes into its flat column; any other fill makes a Value per text.
 *
 * Defined in Value.cpp, so the loop over every text of a long list is compiled with the show engine and not
 * with whichever file asked for the prop.
 *
 * @param v The texts.
 * @param out Value being filled.
 */
void toValue(std::vector<std::string> v, Value& out);
}

#endif // SHOW_VALUE_HPP
