// ElementSpecs.cpp

#include "registry/show/interpret/ElementSpecs.h"

namespace show
{
namespace
{
formatter::Align engineAlign(uint32_t hash)
{
    switch (static_cast<Align>(hash))
    {
        case Align::RIGHT: return formatter::Align::RIGHT;
        case Align::CENTER: return formatter::Align::CENTER;
        case Align::LEFT: break;
    }
    return formatter::Align::LEFT;
}

// h-align is one or two words: a horizontal one (left, right, center) and a vertical one (top, bottom).
formatter::ColSpec headAligned(formatter::ColSpec cs, uint32_t hash)
{
    switch (static_cast<HeadAlign>(hash))
    {
        case HeadAlign::LEFT: return cs.hleft();
        case HeadAlign::RIGHT: return cs.hright();
        case HeadAlign::CENTER: return cs.hcenter();
        case HeadAlign::BOTTOM: return cs.hbottom();
        case HeadAlign::LEFT_BOTTOM: return cs.hleft().hbottom();
        case HeadAlign::RIGHT_BOTTOM: return cs.hright().hbottom();
        case HeadAlign::CENTER_BOTTOM: return cs.hcenter().hbottom();
        case HeadAlign::LEFT_TOP: return cs.hleft();
        case HeadAlign::RIGHT_TOP: return cs.hright();
        case HeadAlign::CENTER_TOP: return cs.hcenter();
        case HeadAlign::TOP: break;
    }
    return cs;
}

// The rule under the header: sep picks dash, plus or custom, fill and gap-fill are single characters, joint sits between columns.
formatter::TableSpec ruled(Node n, formatter::TableSpec spec)
{
    const Attribute* kind = n.attribute(Attr::SEP);
    if (!kind || kind->form != Form::KEYWORD) return spec;

    const auto character = [&n](Attr key, char fallback) {
        const Attribute* a = n.attribute(key);
        return (a && a->form == Form::LITERAL) ? static_cast<char>(a->value) : fallback;
    };
    const std::string_view joint = literalOf(n, Attr::JOINT);
    const char fill = character(Attr::FILL, '-');

    switch (static_cast<TableSep>(kind->value))
    {
        case TableSep::DASH: return spec.sepDash(fill);
        case TableSep::PLUS: return spec.sepPlus(fill, joint.empty() ? std::string_view("+") : joint);
        case TableSep::CUSTOM: return spec.sepCustom(fill, joint, character(Attr::GAP_FILL, ' '));
    }
    return spec;
}
}

formatter::Width separatorWidth(const AttributeReader& attrs, Node n)
{
    formatter::Width width(formatter::Width::Kind::TERMINAL);
    if (const Attribute* a = n.attribute(Attr::WIDTH))
    {
        if (a->form == Form::KEYWORD)
            width = formatter::Width(a->value == static_cast<uint32_t>(WidthKeyword::TABLE)
                                     ? formatter::Width::Kind::TABLE : formatter::Width::Kind::TERMINAL);
        else if (std::optional<uint32_t> w = attrs.number(n, Attr::WIDTH))
            width = formatter::Width(*w);
    }
    return width;
}

formatter::SectSpec sectionSpec(const AttributeReader& attrs, Node n)
{
    formatter::SectSpec spec = formatter::SectSpec{}.indent(attrs.number(n, Attr::INDENT).value_or(2));
    if (attrs.flag(n, Attr::BLANK_BEFORE)) spec = spec.blankBefore();
    if (attrs.flag(n, Attr::BLANK_AFTER)) spec = spec.blankAfter();
    if (std::string_view key = literalOf(n, Attr::LABEL); !key.empty()) spec = spec.key(key);

    if (std::string_view msg = literalOf(n, Attr::EMPTY_TEXT); !msg.empty())
        spec = spec.onEmpty(msg);
    else if (const Attribute* a = n.attribute(Attr::ON_EMPTY); a && a->value == static_cast<uint32_t>(OnEmpty::DROP))
        spec = spec.onEmptyDrop();
    return spec;
}

formatter::KvSpec kvSpec(const AttributeReader& attrs, Node n)
{
    formatter::KvSpec spec;
    if (std::optional<uint32_t> v = attrs.number(n, Attr::VALUE_COL)) spec = spec.valueCol(*v);
    if (std::optional<uint32_t> v = attrs.number(n, Attr::KEY_WIDTH)) spec = spec.keyWidth(*v);
    if (std::optional<uint32_t> v = attrs.number(n, Attr::GAP)) spec = spec.gap(*v);
    if (attrs.flag(n, Attr::SEP_FIRST)) spec = spec.sepFirst();
    return spec;
}

formatter::LegendSpec legendSpec(const AttributeReader& attrs, Node n)
{
    formatter::LegendSpec spec;
    if (std::string_view s = literalOf(n, Attr::SEP); !s.empty()) spec = spec.sep(s);

    // inline is "true" for the default joiner, or the joiner itself; vertical wins when both are given.
    if (std::string_view j = literalOf(n, Attr::INLINE); !j.empty() && !attrs.flag(n, Attr::VERTICAL))
        spec = (j == "true") ? spec.inlined() : spec.inlined(j);
    if (std::optional<uint32_t> v = attrs.number(n, Attr::PER_LINE); v && *v > 0) spec = spec.perLine(*v);
    if (std::optional<uint32_t> v = attrs.number(n, Attr::CONT)) spec = spec.cont(*v);
    if (attrs.flag(n, Attr::HEADING_ALONE)) spec = spec.headingAlone();
    if (attrs.flag(n, Attr::ALIGN_CODES)) spec = spec.alignCodes();
    if (attrs.flag(n, Attr::TRAILING_JOINER)) spec = spec.trailingJoiner();
    if (attrs.flag(n, Attr::KEEP_HEADING_IF_EMPTY)) spec = spec.keepHeadingIfEmpty();
    if (std::string_view open = literalOf(n, Attr::WRAP_OPEN), close = literalOf(n, Attr::WRAP_CLOSE); !open.empty() || !close.empty())
        spec = spec.wrapCode(open, close);
    return spec;
}

formatter::TableSpec tableSpec(const AttributeReader& attrs, Node n)
{
    formatter::TableSpec spec;
    if (std::optional<uint32_t> g = attrs.number(n, Attr::GAP)) spec = spec.gap(*g);
    if (std::optional<uint32_t> g = attrs.number(n, Attr::PREFIX)) spec = spec.prefix(*g);
    if (std::optional<uint32_t> g = attrs.number(n, Attr::SUFFIX_GAP)) spec = spec.suffixGap(*g);
    if (attrs.flag(n, Attr::NO_HEADER)) spec = spec.noHeader();
    if (attrs.flag(n, Attr::HEADER_OVER_PREFIX)) spec = spec.headerOverPrefix();
    if (n.attribute(Attr::HEADER_WHEN_EMPTY)) spec = spec.headerWhenEmpty(attrs.flag(n, Attr::HEADER_WHEN_EMPTY));
    if (n.attribute(Attr::FIT)) spec = spec.fit(attrs.flag(n, Attr::FIT));
    if (std::string_view key = literalOf(n, Attr::LABEL); !key.empty()) spec = spec.key(key);
    return ruled(n, spec);
}

formatter::ColSpec columnSpec(const AttributeReader& attrs, Node n)
{
    formatter::ColSpec cs;
    if (const Attribute* a = n.attribute(Attr::ALIGN)) cs.cellAlign = engineAlign(a->value);
    if (std::optional<uint32_t> w = attrs.number(n, Attr::W)) cs = cs.w(*w);
    if (std::optional<uint32_t> w = attrs.number(n, Attr::MIN)) cs = cs.min(*w);
    if (std::optional<uint32_t> w = attrs.number(n, Attr::MAX)) cs = cs.max(*w);
    if (std::optional<uint32_t> g = attrs.number(n, Attr::GAP)) cs = cs.gap(*g);
    if (std::optional<uint32_t> c = attrs.number(n, Attr::CONT)) cs = cs.cont(*c);
    if (n.attribute(Attr::HEADER_COUNTS)) cs = cs.headerCounts(attrs.flag(n, Attr::HEADER_COUNTS));
    if (const Attribute* h = n.attribute(Attr::H_ALIGN); h && h->form == Form::KEYWORD) cs = headAligned(cs, h->value);
    if (attrs.flag(n, Attr::WRAP)) cs = cs.wrap();
    if (attrs.flag(n, Attr::TRUNCATE)) cs = cs.truncate();
    if (attrs.flag(n, Attr::ELLIPSIS)) cs = cs.ellipsis();
    if (std::string_view key = literalOf(n, Attr::LABEL); !key.empty()) cs = cs.key(key);
    return cs;
}

formatter::Align groupAlign(Node n)
{
    const Attribute* a = n.attribute(Attr::ALIGN);
    return a ? engineAlign(a->value) : formatter::Align::LEFT;
}
}
