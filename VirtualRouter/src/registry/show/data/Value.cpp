// Value.cpp

#include "registry/show/data/Value.hpp"

#include <charconv>
#include <cstring>
#include <string>

namespace show
{
std::optional<double> numberText(std::string_view text)
{
    if (text.empty()) return std::nullopt;

    // from_chars only accepts a sign, a digit, a point, or inf/nan; nearly every other text can be refused on its first byte.
    const char first = text.front();
    const bool digit = first >= '0' && first <= '9';
    if (!startsLikeNumber(first)) return std::nullopt;

    // A text that starts with a digit is a number only if every byte can belong to one; a version or an address stops at its first dot and never is.
    if (digit)
    {
        uint64_t whole = 0;
        bool plain = true;
        int dots = 0;
        for (const char c : text)
        {
            if (c >= '0' && c <= '9') { whole = whole * 10 + static_cast<uint64_t>(c - '0'); continue; }
            plain = false;
            if (c == '.' && ++dots > 1) return std::nullopt; // An address or a version, not a number.
            if (c != '.' && c != 'e' && c != 'E' && c != '+' && c != '-') return std::nullopt;
        }
        // A short run of digits is exactly representable, so it needs no general parse.
        if (plain && text.size() <= 15) return static_cast<double>(whole);
    }

    double d = 0;
    const char* end = text.data() + text.size();
    auto [p, ec] = std::from_chars(text.data(), end, d);
    if (ec != std::errc() || p != end) return std::nullopt;
    return d;
}

void toValue(std::vector<std::string> v, Value& out, FlatTarget* target)
{
    if (FlatTarget* flat = flatFor(target, out))
    {
        out.isList = true;
        flat->sink->begin(v.size());
        for (const std::string& text : v) flat->sink->push(text);
        flat->sink->finish();
        flat->used = true;
        return;
    }
    toValueList(std::move(v), out);
}
}
