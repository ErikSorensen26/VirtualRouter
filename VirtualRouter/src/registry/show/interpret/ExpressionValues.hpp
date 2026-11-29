/**
 * @file ExpressionValues.hpp
 * @brief The Values an expression makes, shared by its parser and its evaluator.
 * @ingroup SHOW
 */

#ifndef SHOW_EXPRESSION_VALUES_HPP
#define SHOW_EXPRESSION_VALUES_HPP

#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

#include "registry/show/data/Value.hpp"

namespace show
{
/// @brief The number a value spells; a list spells none.
inline std::optional<double> numberOf(const Value& v)
{
    if (v.isList) return std::nullopt;
    return numberText(v.text);
}

inline Value textValue(std::string s)
{
    Value v;
    v.text = std::move(s);
    return v;
}

inline Value booleanValue(bool b)
{
    return textValue(b ? "true" : "false");
}

/// @brief @p d as text: a whole number that is exact is written without a point or an exponent.
inline Value numericValue(double d)
{
    if (std::isfinite(d) && d == std::trunc(d) && std::fabs(d) < 1e15)
        return textValue(std::to_string(static_cast<long long>(d)));

    char buf[32];
    auto [p, ec] = std::to_chars(buf, buf + sizeof(buf), d);
    return textValue(std::string(buf, p));
}
}

#endif // SHOW_EXPRESSION_VALUES_HPP
