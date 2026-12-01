/**
 * @file RowReaders.hpp
 * @brief Reads one plain-member prop of a child stat as text, length or truth, without making a Value for it.
 * @ingroup SHOW
 */

#ifndef SHOW_ROW_READERS_HPP
#define SHOW_ROW_READERS_HPP

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "utils/TypeTraits.hpp"
#include "registry/show/data/PropVisit.hpp"
#include "utils/text/ValueText.hpp"
#include "registry/show/data/Sources.hpp"
#include "registry/show/data/StatReflection.hpp"
#include "registry/show/data/Value.hpp"

namespace show::binding
{
/// @brief Appends the text a column cell holds for @p v, without a Value to put it in.
template <typename V>
void appendLeaf(std::string& out, const V& v)
{
    using T = std::remove_cvref_t<V>;
    if constexpr (utils::IsOptional<T>::value)
    {
        if (v) appendLeaf(out, *v);
    }
    else if constexpr (isStringLike<T>) out.append(std::string_view(v));
    else if constexpr (std::is_same_v<T, bool>) out.append(v ? "true" : "false");
    else if constexpr (std::is_integral_v<T>)
    {
        char digits[24];
        const auto end = std::to_chars(digits, digits + sizeof digits, static_cast<std::conditional_t<std::is_signed_v<T>, int64_t, uint64_t>>(v));
        out.append(digits, end.ptr);
    }
    else out += propText(v);
}

/// @brief @p v spelled into a buffer this thread reuses; valid until the next spell() of the same type.
template <typename V>
const std::string& spell(const V& v)
{
    static thread_local std::string spelled;
    spelled.clear();
    appendLeaf(spelled, v);
    return spelled;
}

/// @brief Calls @p f with what prop @p I of a child of type @p Child answers: a getter's result or a data member's value.
template <typename Child, std::size_t I, typename F>
[[gnu::always_inline]] inline decltype(auto) withProp(const void* child, F&& f)
{
    constexpr std::meta::info member = refl::propTable<Child>[I];
    Child& self = *const_cast<Child*>(static_cast<const Child*>(child));
    if constexpr (std::meta::is_function(member)) return f(self.[:member:]());
    else
    {
        using Member = std::remove_cvref_t<decltype(self.[:member:])>;
        if constexpr (IsAtomic<Member>) return f(self.[:member:].load());
        else return f(self.[:member:]);
    }
}

/// @brief Enum member truths indexed by value: 1, 0, -1 (spell it), or 2 (no such member).
template <typename E>
struct EnumTruthTable
{
    std::array<int8_t, 256> code;
    bool allInRange = true;
};

/// @brief The truth of every member of @p E, read from the same declaration the spelling uses.
template <typename E>
const EnumTruthTable<E>& enumTruths()
{
    static const EnumTruthTable<E> table = []
    {
        EnumTruthTable<E> out;
        out.code.fill(2);
        for (const auto& e : utils::enumLabels<E>())
        {
            if (e.value < 0 || static_cast<std::make_unsigned_t<std::underlying_type_t<E>>>(e.value) >= out.code.size()) { out.allInRange = false; continue; }
            const bool usable = e.length != 0 && !e.multiline;
            out.code[static_cast<size_t>(e.value)] = usable ? (truthyText(std::string_view(e.text, e.length)) ? 1 : 0) : -1;
        }
        return out;
    }();
    return table;
}

/// @brief Whether an enum member's text reads as true; -1 when it must be spelled and tested the ordinary way.
template <typename E>
int enumTextTruth(E v) noexcept
{
    const auto under = std::to_underlying(v);
    const EnumTruthTable<E>& t = enumTruths<E>();
    if (t.allInRange && under >= 0 && static_cast<std::make_unsigned_t<std::underlying_type_t<E>>>(under) < t.code.size())
    {
        const int8_t c = t.code[static_cast<size_t>(under)];
        return c == 2 ? -1 : c;
    }
    return -1;
}

/// @brief True only for the types utils::formatLength() measures itself, so no conversion picks another type's.
template <typename T>
inline constexpr bool hasFormatLength = (std::is_integral_v<T> && !std::is_same_v<T, bool>) || isStringLike<T> ||
    utils::SelfFormatted<T> || utils::FormattableEnum<T>;

/**
 * @brief The length of the text of @p v, found without making it where the type allows; SIZE_MAX when it spans lines.
 *
 * The per-type answer comes from utils::formatLength(), which asks a self-formatted type itself; this
 * only unwraps an optional, handles a bool's keyword, and spells the value the
 * ordinary way for a type that has no length overload.
 *
 * @param v Value to measure.
 * @return The length, or SIZE_MAX.
 */
template <typename V>
[[gnu::always_inline]] inline size_t leafLength(const V& v)
{
    using T = std::remove_cvref_t<V>;
    if constexpr (utils::IsOptional<T>::value) return v ? leafLength(*v) : 0;
    else if constexpr (std::is_same_v<T, bool>) return v ? 4 : 5;
    else if constexpr (hasFormatLength<T>)
    {
        utils::TextSize size;
        if constexpr (isStringLike<T>) size = utils::formatLength(std::string_view(v));
        else size = utils::formatLength(v);
        return size.multiline ? SIZE_MAX : size.length;
    }
    else
    {
        const std::string& spelled = spell(v);
        return spelled.find('\n') == std::string::npos ? spelled.size() : SIZE_MAX;
    }
}

/// @brief Whether the text of @p v is true, as the stat's own text would be, found without making it where the type allows.
template <typename V>
[[gnu::always_inline]] inline bool leafTruth(const V& v)
{
    using T = std::remove_cvref_t<V>;
    if constexpr (utils::IsOptional<T>::value) return v ? leafTruth(*v) : false;
    else if constexpr (isStringLike<T>) return truthyText(std::string_view(v));
    else if constexpr (std::is_same_v<T, bool>) return v;
    else if constexpr (std::is_integral_v<T>) return v != 0;
    else if constexpr (utils::SelfFormatted<T>) return true; // utils::ToString text is never empty, "false" or a number
    else if constexpr (std::is_enum_v<T>)
    {
        const int known = enumTextTruth(v);
        return known >= 0 ? known != 0 : truthyText(spell(v));
    }
    else return truthyText(spell(v));
}

/// @brief Appends the text of prop @p I of a child of type @p Child.
template <typename Child, std::size_t I>
void readProp(const void* child, std::string& out)
{
    withProp<Child, I>(child, [&out](const auto& v) { appendLeaf(out, v); });
}

/// @brief The length of prop @p I of a child of type @p Child.
template <typename Child, std::size_t I>
[[gnu::always_inline]] inline size_t lengthProp(const void* child)
{
    return withProp<Child, I>(child, [](const auto& v) { return leafLength(v); });
}

/// @brief The truth of prop @p I of a child of type @p Child.
template <typename Child, std::size_t I>
[[gnu::always_inline]] inline bool truthProp(const void* child)
{
    return withProp<Child, I>(child, [](const auto& v) { return leafTruth(v); });
}

/**
 * @brief True when prop @p I of @p Child can be read by row.
 *
 * Answered from the declaration rather than by comparing what @ref readersOf returns against empty: under the
 * undefined sanitizer a function-pointer comparison is not a constant expression, and this asks the same question.
 *
 * @return True if it has one.
 */
template <typename Child, std::size_t I>
constexpr bool hasReader()
{
    constexpr std::meta::info member = refl::propTable<Child>[I];
    if constexpr (std::meta::is_function(member))
        return std::meta::parameters_of(member).size() == 0 && !IsStatList<refl::ReturnOf<member>>;
    else
    {
        using Member = decltype(std::declval<Child&>().[:member:]);
        return !(IsStatTraverse<Member> || IsStatViewMarker<Member> || IsStatList<Member>);
    }
}

/// @brief The readers of prop @p I of @p Child: a value data member or a no-parameter getter that returns no list gets them, and only for those are they instantiated.
template <typename Child, std::size_t I>
constexpr PropReaders readersOf()
{
    if constexpr (hasReader<Child, I>())
    {
        constexpr bool plain = !std::meta::is_function(refl::propTable<Child>[I]);
        return PropReaders{&readProp<Child, I>, &lengthProp<Child, I>, &truthProp<Child, I>, plain};
    }
    else return PropReaders{};
}

/// @brief The readers of the prop named by @p tok of a child of type @p Child; empty when it has none.
template <typename Child>
PropReaders findReaders(uint32_t tok)
{
    PropReaders found;
    forEachProp<Child>([&](auto index) {
        constexpr std::size_t I = decltype(index)::value;
        if (refl::propHash<Child, I> != tok) return false;
        found = readersOf<Child, I>();
        return true;
    });
    return found;
}
}

#endif // SHOW_ROW_READERS_HPP
