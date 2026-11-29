/**
 * @file ElementSpecs.h
 * @brief Turns the attributes of a format's block elements into the layout engine's specs.
 * @ingroup SHOW
 *
 * The specs borrow the literal texts of the compiled format, which outlives the render.
 */

#ifndef SHOW_ELEMENT_SPECS_H
#define SHOW_ELEMENT_SPECS_H

#include "registry/show/interpret/Attributes.h"
#include "registry/show/format/Specs.hpp"

namespace show
{
/// @brief The width of a SEP element's rule: the table's, the terminal's (the default), or a literal or computed one.
formatter::Width separatorWidth(const AttributeReader& attrs, Node n);

formatter::SectSpec sectionSpec(const AttributeReader& attrs, Node n);
formatter::KvSpec kvSpec(const AttributeReader& attrs, Node n);
formatter::LegendSpec legendSpec(const AttributeReader& attrs, Node n);
formatter::TableSpec tableSpec(const AttributeReader& attrs, Node n);
formatter::ColSpec columnSpec(const AttributeReader& attrs, Node n);

/// @brief Where a TGROUP's label sits over its columns.
formatter::Align groupAlign(Node n);
}

#endif // SHOW_ELEMENT_SPECS_H
