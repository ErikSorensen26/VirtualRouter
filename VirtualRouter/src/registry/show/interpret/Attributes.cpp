// Attributes.cpp

#include "registry/show/interpret/Attributes.h"

#include <charconv>

#include "utils/TokenHash.hpp"

namespace show
{
std::string AttributeReader::text(Node n, Attr key) const
{
    const Attribute* a = n.attribute(key);
    if (!a) return {};
    if (a->form == Form::EXPR) return plans.expression(n.str(a->value)).evaluate(values).text;
    if (a->form == Form::LITERAL) return std::string(n.str(a->value));
    return {};
}

std::optional<uint32_t> AttributeReader::number(const ElementNumber& n) const
{
    switch (n.kind)
    {
        case ElementNumber::Kind::NONE: return std::nullopt;
        case ElementNumber::Kind::LITERAL: return n.literal;
        case ElementNumber::Kind::EXPR: break;
    }
    const std::string v = n.expr->evaluate(values).text;
    uint32_t parsed = 0;
    auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), parsed);
    return ec == std::errc() ? std::optional(parsed) : std::nullopt;
}

bool AttributeReader::flag(Node n, Attr key) const
{
    const Attribute* a = n.attribute(key);
    if (!a) return false;
    if (a->form == Form::EXPR) return plans.expression(n.str(a->value)).holds(values);
    if (a->form == Form::KEYWORD) return a->value != "false"_tok;
    return a->value != 0;
}
}
