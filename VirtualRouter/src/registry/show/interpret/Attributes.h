/**
 * @file Attributes.h
 * @brief Reads an element's attributes, evaluating the ones written as expressions.
 * @ingroup SHOW
 */

#ifndef SHOW_ATTRIBUTES_H
#define SHOW_ATTRIBUTES_H

#include <cstdint>
#include <optional>
#include <string>

#include "registry/show/interpret/Plan.h"

namespace show
{
/**
 * @brief The values of element attributes for one render.
 * @ingroup SHOW
 */
class AttributeReader
{
public:
    AttributeReader(PlanStore& plans, const ShowContext& values) : plans(plans), values(values) {}

    /// @brief The attribute as text: the literal as-is, or an expression's evaluated text; empty otherwise.
    std::string text(Node n, Attr key) const;

    /// @brief A resolved number: the literal, or the expression's text parsed as one; nullopt when absent or not a number.
    std::optional<uint32_t> number(const ElementNumber& n) const;

    /// @brief number() of the attribute @p key of @p n.
    std::optional<uint32_t> number(Node n, Attr key) const { return number(plans.numberOf(n, key)); }

    /// @brief The attribute as a boolean: an expression's truth, a keyword other than "false", or a nonzero literal.
    bool flag(Node n, Attr key) const;

private:
    PlanStore& plans;
    const ShowContext& values;
};
}

#endif // SHOW_ATTRIBUTES_H
