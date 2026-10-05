/**
 * TODO add doxy comment
 */

#ifndef ELEMENT_SCHEMA_HPP
#define ELEMENT_SCHEMA_HPP

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include "Element.hpp"

namespace show
{
enum class Kind : uint8_t
{
    BOOL, COUNT, POSITIVE, CHAR,
    TEXT, JSON_KEY, SHOW_LIST, NCNAME, EXPR,
    ALIGN, HEAD_ALIGN, ON_EMPTY, TABLE_SEP, DURATION_STYLE,
    COLOR, BASE_COLOR, WIDTH
};

namespace group
{
enum : uint8_t
{
    COND = 1,
    STYLE = 2,
    JSON = 4,
    INDENT = 8
};
}

namespace content
{
enum : uint8_t
{
    BLOCK = 1,
    INLINE = 2,
    TEXT = 4
};
}

struct ElementSpec
{
    Element::Type type;
    std::string_view name;
    uint8_t groups;
    uint8_t content;
    std::span<const Element::Type> children;
    bool openAttrs;
};

struct AttrSpec
{
    Element::Type element;
    Attr key;
    Kind kind;
    bool required;
    std::optional<std::string_view> defaultText;
};

struct GroupAttrSpec
{
    uint8_t group;
    Attr key;
    Kind kind;
};

struct AttrRule
{
    Kind kind;
    bool required;
    std::optional<std::string_view> defaultText;
};

namespace tables
{
using namespace group;
using namespace content;

constexpr ElementSpec node(
    Element::Type type, std::string_view name, uint8_t groups,
    uint8_t content = 0, std::span<const Element::Type> children = {},
    bool openAttrs = false)
{
    return {type, name, groups, content, children, openAttrs};
}

constexpr AttrSpec opt(Element::Type e, Attr k, Kind kind)
{
    return {e, k, kind, false, std::nullopt};
}

constexpr AttrSpec req(Element::Type e, Attr k, Kind kind)
{
    return {e, k, kind, true, std::nullopt};
}

constexpr AttrSpec dflt(Element::Type e, Attr k, Kind kind, std::string_view text)
{
    return {e, k, kind, false, text};
}

// Children a node names explicitly
inline constexpr std::array kLineKids{Element::Type::HANG};
inline constexpr std::array kProseKids{Element::Type::HANG};
inline constexpr std::array kKvKids{Element::Type::KV_E, Element::Type::LINE};
inline constexpr std::array kSectionKids{Element::Type::TITLE};
inline constexpr std::array kLegendKids{Element::Type::LEGEND_E, Element::Type::BREAK};
inline constexpr std::array kTableKids{Element::Type::THEAD, Element::Type::COL, Element::Type::TGROUP, Element::Type::ROWS, Element::Type::ROW, Element::Type::EMPTY};
inline constexpr std::array kRepeatKids{Element::Type::SKIP, Element::Type::EMPTY};
inline constexpr std::array kListKids{Element::Type::SKIP};
inline constexpr std::array kTgroupKids{Element::Type::COL, Element::Type::TGROUP};
inline constexpr std::array kRowsKids{Element::Type::SKIP, Element::Type::PREFIX, Element::Type::CELL, Element::Type::SUFFIX, Element::Type::DETAIL};
inline constexpr std::array kRowKids{Element::Type::PREFIX, Element::Type::CELL, Element::Type::SUFFIX, Element::Type::DETAIL};

inline constexpr ElementSpec kElements[] =
{
    // document
    node(Element::Type::SHOW, "show", 0, BLOCK),
 
    // block nodes
    node(Element::Type::LINE, "line", COND | STYLE | INDENT, INLINE, kLineKids),
    node(Element::Type::PROSE, "prose", COND | STYLE | INDENT, INLINE, kProseKids),
    node(Element::Type::BLANK, "blank", COND),
    node(Element::Type::SEP, "sep", COND | STYLE | INDENT, TEXT),
    node(Element::Type::RAW, "raw", COND | STYLE | JSON, TEXT),
    node(Element::Type::KV, "kv", COND | INDENT, 0, kKvKids),
    node(Element::Type::SECTION, "section", COND | JSON, BLOCK, kSectionKids),
    node(Element::Type::INDENT, "indent", COND, BLOCK),
    node(Element::Type::TABLE, "table", COND | INDENT, 0, kTableKids),
    node(Element::Type::LEGEND, "legend", COND | INDENT, 0, kLegendKids),
    node(Element::Type::REPEAT, "repeat", COND | INDENT, BLOCK, kRepeatKids),
    node(Element::Type::LIST, "list", COND | STYLE | INDENT, INLINE, kListKids),
    node(Element::Type::FRAGMENT, "fragment", COND | INDENT, 0, {}, true),
 
    // block children
    node(Element::Type::KV_E, "kv/e", COND | STYLE, INLINE),
    node(Element::Type::LEGEND_E, "legend/e", COND | STYLE, INLINE),
    node(Element::Type::BREAK, "break", COND),
    node(Element::Type::TITLE, "title", COND | STYLE, INLINE),
    node(Element::Type::EMPTY, "empty", 0, BLOCK),
    node(Element::Type::SKIP, "skip", COND),
 
    // table children
    node(Element::Type::THEAD, "thead", COND | STYLE, INLINE),
    node(Element::Type::COL, "col", COND),
    node(Element::Type::TGROUP, "tgroup", COND, 0, kTgroupKids),
    node(Element::Type::ROWS, "rows", COND, 0, kRowsKids),
    node(Element::Type::ROW, "row", COND | JSON, 0, kRowKids),
    node(Element::Type::PREFIX, "prefix", COND | STYLE, INLINE),
    node(Element::Type::SUFFIX, "suffix", COND | STYLE, INLINE),
    node(Element::Type::CELL, "cell", COND | STYLE, INLINE),
    node(Element::Type::DETAIL, "detail", COND | STYLE | INDENT, INLINE),
 
    // inline nodes
    node(Element::Type::SPAN, "span", COND | STYLE | JSON, INLINE),
    node(Element::Type::B, "b", COND | STYLE | JSON, INLINE),
    node(Element::Type::UP, "up", COND | STYLE | JSON, INLINE),
    node(Element::Type::QUOTED, "quoted", COND | STYLE | JSON, INLINE),
    node(Element::Type::PAREN, "paren", COND | STYLE | JSON, INLINE),
    node(Element::Type::BRACKET, "bracket", COND | STYLE | JSON, INLINE),
    node(Element::Type::BT, "bt", COND | JSON, INLINE),
    node(Element::Type::GROUP, "group", COND | STYLE | JSON, INLINE),
    node(Element::Type::JOIN, "join", COND | STYLE | JSON, INLINE),
    node(Element::Type::LINES, "lines", COND | STYLE | JSON, INLINE),
    node(Element::Type::PAD, "pad", COND | STYLE | JSON, INLINE),
    node(Element::Type::RJUST, "rjust", COND | STYLE | JSON, INLINE),
    node(Element::Type::CENTER, "center", COND | STYLE | JSON, INLINE),
    node(Element::Type::TAB, "tab", COND),
    node(Element::Type::HANG, "hang", 0),
 
    // leaf formatters: the text content is the value to format
    node(Element::Type::COMMUNITY, "community", COND | STYLE | JSON, TEXT),
    node(Element::Type::DURATION, "duration", COND | STYLE | JSON, TEXT),
    node(Element::Type::X, "x", COND | STYLE | JSON, TEXT),
    node(Element::Type::ZPAD, "zpad", COND | STYLE | JSON, TEXT),
    node(Element::Type::FIXED, "fixed", COND | STYLE | JSON, TEXT),
    node(Element::Type::PCT, "pct", COND | STYLE | JSON, TEXT),
    node(Element::Type::ASN, "asn", COND | STYLE | JSON, TEXT),
};

inline constexpr GroupAttrSpec kGroupAttrs[] =
{
    {COND, Attr::SHOW, Kind::SHOW_LIST},
    {COND, Attr::IF, Kind::EXPR},
    {COND, Attr::UNLESS, Kind::EXPR},
    {STYLE, Attr::COLOR, Kind::COLOR},
    {JSON, Attr::LABEL, Kind::JSON_KEY},
    {INDENT, Attr::INDENT, Kind::COUNT}
};

inline constexpr AttrSpec kAttrs[] =
{
    // line
    opt(Element::Type::LINE, Attr::CENTER, Kind::COUNT),
 
    // blank
    dflt(Element::Type::BLANK, Attr::COUNT, Kind::POSITIVE, "1"),
 
    // sep
    req(Element::Type::SEP, Attr::WIDTH, Kind::WIDTH),
 
    // raw
    dflt(Element::Type::RAW, Attr::INDENTED, Kind::BOOL,     "false"),
    opt(Element::Type::RAW, Attr::LINENO, Kind::SHOW_LIST),
    dflt(Element::Type::RAW, Attr::LINENO_WIDTH, Kind::POSITIVE, "3"),
 
    // kv
    opt(Element::Type::KV, Attr::SEP, Kind::TEXT),
    dflt(Element::Type::KV, Attr::SEP_FIRST, Kind::BOOL,  "false"),
    opt(Element::Type::KV, Attr::VALUE_COL, Kind::COUNT),
    opt(Element::Type::KV, Attr::KEY_WIDTH, Kind::COUNT),
    dflt(Element::Type::KV, Attr::GAP, Kind::COUNT, "1"),
 
    // section
    dflt(Element::Type::SECTION, Attr::INDENT, Kind::COUNT,    "2"),
    dflt(Element::Type::SECTION, Attr::BLANK_BEFORE, Kind::BOOL,     "false"),
    dflt(Element::Type::SECTION, Attr::BLANK_AFTER, Kind::BOOL,     "false"),
    dflt(Element::Type::SECTION, Attr::ON_EMPTY, Kind::ON_EMPTY, "keep"),
    opt(Element::Type::SECTION, Attr::EMPTY_TEXT, Kind::TEXT),
 
    // indent
    opt(Element::Type::INDENT, Attr::BY, Kind::COUNT),
    opt(Element::Type::INDENT, Attr::ABS, Kind::COUNT),
 
    // table
    req(Element::Type::TABLE, Attr::LABEL, Kind::JSON_KEY),
    dflt(Element::Type::TABLE, Attr::NO_HEADER, Kind::BOOL,      "false"),
    dflt(Element::Type::TABLE, Attr::HEADER_WHEN_EMPTY, Kind::BOOL,      "true"),
    dflt(Element::Type::TABLE, Attr::HEADER_OVER_PREFIX, Kind::BOOL,      "false"),
    dflt(Element::Type::TABLE, Attr::FIT, Kind::BOOL,      "true"),
    dflt(Element::Type::TABLE, Attr::GAP, Kind::COUNT,     "1"),
    dflt(Element::Type::TABLE, Attr::PREFIX, Kind::COUNT,     "0"),
    dflt(Element::Type::TABLE, Attr::SUFFIX_GAP, Kind::COUNT,     "1"),
    opt(Element::Type::TABLE, Attr::SEP, Kind::TABLE_SEP),
    dflt(Element::Type::TABLE, Attr::FILL, Kind::CHAR,      "-"),
    opt(Element::Type::TABLE, Attr::JOINT, Kind::TEXT),
    opt(Element::Type::TABLE, Attr::GAP_FILL, Kind::CHAR),
 
    // legend
    req(Element::Type::LEGEND, Attr::HEADING, Kind::TEXT),
    opt(Element::Type::LEGEND, Attr::INLINE, Kind::TEXT),
    dflt(Element::Type::LEGEND, Attr::VERTICAL, Kind::BOOL,  "false"),
    dflt(Element::Type::LEGEND, Attr::SEP, Kind::TEXT,  " - "),
    dflt(Element::Type::LEGEND, Attr::PER_LINE, Kind::COUNT, "0"),
    opt(Element::Type::LEGEND, Attr::CONT, Kind::COUNT),
    dflt(Element::Type::LEGEND, Attr::HEADING_ALONE, Kind::BOOL,  "false"),
    dflt(Element::Type::LEGEND, Attr::ALIGN_CODES, Kind::BOOL,  "false"),
    dflt(Element::Type::LEGEND, Attr::TRAILING_JOINER, Kind::BOOL,  "false"),
    dflt(Element::Type::LEGEND, Attr::KEEP_HEADING_IF_EMPTY, Kind::BOOL,  "false"),
    opt(Element::Type::LEGEND, Attr::WRAP_OPEN, Kind::TEXT),
    opt(Element::Type::LEGEND, Attr::WRAP_CLOSE, Kind::TEXT),
 
    // repeat
    req(Element::Type::REPEAT, Attr::IN, Kind::EXPR),
    req(Element::Type::REPEAT, Attr::LABEL, Kind::JSON_KEY),
 
    // list
    req(Element::Type::LIST, Attr::IN, Kind::EXPR),
    req(Element::Type::LIST, Attr::LABEL, Kind::JSON_KEY),
 
    // fragment: `name`, plus any other attribute as a string parameter
    req(Element::Type::FRAGMENT, Attr::NAME, Kind::NCNAME),
 
    // e (in kv)
    req(Element::Type::KV_E, Attr::KEY, Kind::TEXT),
    req(Element::Type::KV_E, Attr::LABEL, Kind::JSON_KEY),
    opt(Element::Type::KV_E, Attr::SEP, Kind::TEXT),
 
    // e (in legend)
    req(Element::Type::LEGEND_E, Attr::CODE, Kind::TEXT),
 
    // col
    req(Element::Type::COL, Attr::LABEL, Kind::JSON_KEY),
    opt(Element::Type::COL, Attr::TITLE, Kind::TEXT),
    dflt(Element::Type::COL, Attr::ALIGN, Kind::ALIGN,      "left"),
    opt(Element::Type::COL, Attr::H_ALIGN, Kind::HEAD_ALIGN),
    opt(Element::Type::COL, Attr::W, Kind::COUNT),
    opt(Element::Type::COL, Attr::MIN, Kind::COUNT),
    opt(Element::Type::COL, Attr::MAX, Kind::COUNT),
    opt(Element::Type::COL, Attr::GAP, Kind::COUNT),
    opt(Element::Type::COL, Attr::CONT, Kind::COUNT),
    dflt(Element::Type::COL, Attr::WRAP, Kind::BOOL,       "false"),
    dflt(Element::Type::COL, Attr::TRUNCATE, Kind::BOOL,       "false"),
    dflt(Element::Type::COL, Attr::ELLIPSIS, Kind::BOOL,       "false"),
    dflt(Element::Type::COL, Attr::HEADER_COUNTS, Kind::BOOL,       "true"),
 
    // tgroup
    req(Element::Type::TGROUP, Attr::TITLE, Kind::TEXT),
    dflt(Element::Type::TGROUP, Attr::ALIGN, Kind::ALIGN, "left"),
 
    // rows
    req(Element::Type::ROWS, Attr::IN, Kind::EXPR),
 
    // bt: redeclares the global `color` as required and base-only
    req(Element::Type::BT, Attr::COLOR, Kind::BASE_COLOR),
 
    // group
    req(Element::Type::GROUP, Attr::SEP, Kind::TEXT),
 
    // join
    req(Element::Type::JOIN, Attr::IN, Kind::EXPR),
    req(Element::Type::JOIN, Attr::SEP, Kind::TEXT),
    opt(Element::Type::JOIN, Attr::PER_LINE, Kind::POSITIVE),
 
    // lines
    opt(Element::Type::LINES, Attr::IN, Kind::EXPR),
 
    // pad, rjust, center
    req(Element::Type::PAD, Attr::WIDTH, Kind::COUNT),
    req(Element::Type::RJUST, Attr::WIDTH, Kind::COUNT),
    req(Element::Type::CENTER, Attr::WIDTH, Kind::COUNT),
 
    // tab
    req(Element::Type::TAB, Attr::COL, Kind::COUNT),
 
    // leaf formatters
    req(Element::Type::DURATION, Attr::STYLE, Kind::DURATION_STYLE),
 
    dflt(Element::Type::X, Attr::DIGITS, Kind::COUNT, "0"),
    dflt(Element::Type::X, Attr::PREFIX, Kind::BOOL,  "true"),
    dflt(Element::Type::X, Attr::UPPER, Kind::BOOL,  "false"),
 
    req(Element::Type::ZPAD, Attr::WIDTH, Kind::COUNT),
    req(Element::Type::FIXED, Attr::PRECISION, Kind::COUNT),
    dflt(Element::Type::PCT, Attr::PRECISION, Kind::COUNT, "0"),
    dflt(Element::Type::ASN, Attr::DOT, Kind::BOOL,  "false"),
};
}

constexpr const ElementSpec* find(Element::Type type)
{
    for (const ElementSpec& e : tables::kElements)
        if (e.type == type)
            return &e;
    return nullptr;
}

constexpr bool isBlock(Element::Type t)
{
    switch (t)
    {
        case Element::Type::LINE:
        case Element::Type::PROSE:
        case Element::Type::BLANK:
        case Element::Type::SEP:
        case Element::Type::RAW:
        case Element::Type::KV:
        case Element::Type::SECTION:
        case Element::Type::INDENT:
        case Element::Type::TABLE:
        case Element::Type::LEGEND:
        case Element::Type::REPEAT:
        case Element::Type::LIST:
        case Element::Type::FRAGMENT:
            return true;
        default:
            return false;
    }
}

constexpr bool isInline(Element::Type t)
{
    switch (t)
    {
        case Element::Type::SPAN:
        case Element::Type::B:
        case Element::Type::UP:
        case Element::Type::QUOTED:
        case Element::Type::PAREN:
        case Element::Type::BRACKET:
        case Element::Type::BT:
        case Element::Type::GROUP:
        case Element::Type::JOIN:
        case Element::Type::LINES:
        case Element::Type::PAD:
        case Element::Type::RJUST:
        case Element::Type::CENTER:
        case Element::Type::TAB:
        case Element::Type::COMMUNITY:
        case Element::Type::DURATION:
        case Element::Type::X:
        case Element::Type::ZPAD:
        case Element::Type::FIXED:
        case Element::Type::PCT:
        case Element::Type::ASN:
            return true;
        default:
            return false;
    }
}

constexpr bool allowsChildren(Element::Type parent, Element::Type child)
{
    const ElementSpec* p = find(parent);
    if (!p)
        return false;
    if ((p->content & content::BLOCK) && isBlock(child))
        return true;
    if ((p->content & content::INLINE) && isInline(child))
        return true;
    for (Element::Type c : p->children)
        if (c == child) return true;
    return false;
}

constexpr bool allowsText(Element::Type parent)
{
    const ElementSpec* p = find(parent);
    return p && (p->content & (content::INLINE | content::TEXT));
}

constexpr std::optional<AttrRule> attrRule(Element::Type type, uint32_t key)
{
    const ElementSpec* e = find(type);
    if (!e) return std::nullopt;
    for (const AttrSpec& a : tables::kAttrs)
        if (a.element == type && static_cast<uint32_t>(a.key) == key)
            return AttrRule{a.kind, a.required, a.defaultText};
    for (const GroupAttrSpec& g : tables::kGroupAttrs)
        if ((e->groups & g.group) && static_cast<uint32_t>(g.key) == key)
            return AttrRule{g.kind, false, std::nullopt};
    if (e->openAttrs)
        return AttrRule{Kind::TEXT, false, std::nullopt};
    return std::nullopt;
}

namespace domain
{
inline constexpr std::array kAlign =
{
    Align::LEFT,
    Align::RIGHT,
    Align::CENTER
};

inline constexpr std::array kHeadAlign =
{
    HeadAlign::LEFT,
    HeadAlign::RIGHT,
    HeadAlign::CENTER,
    HeadAlign::TOP,
    HeadAlign::BOTTOM,
    HeadAlign::LEFT_TOP,
    HeadAlign::LEFT_BOTTOM,
    HeadAlign::RIGHT_TOP,
    HeadAlign::RIGHT_BOTTOM,
    HeadAlign::CENTER_TOP,
    HeadAlign::CENTER_BOTTOM
};

inline constexpr std::array kOnEmpty =
{
    OnEmpty::KEEP,
    OnEmpty::DROP
};

inline constexpr std::array kTableSep =
{
    TableSep::DASH,
    TableSep::PLUS,
    TableSep::CUSTOM
};

inline constexpr std::array kWidthKeyword =
{
    WidthKeyword::TERM,
    WidthKeyword::TABLE
};

inline constexpr std::array kDurationStyle =
{
    DurationStyle::HMS,
    DurationStyle::SHORT,
    DurationStyle::UPTIME,
    DurationStyle::LONG,
    DurationStyle::SPARSE
};

inline constexpr std::array kColor =
{
    Color::BLACK,
    Color::RED,
    Color::GREEN,
    Color::YELLOW,
    Color::BLUE,
    Color::MAGENTA,
    Color::CYAN,
    Color::WHITE,
    Color::BRIGHT_BLACK,
    Color::BRIGHT_RED,
    Color::BRIGHT_GREEN,
    Color::BRIGHT_YELLOW,
    Color::BRIGHT_BLUE,
    Color::BRIGHT_MAGENTA,
    Color::BRIGHT_CYAN,
    Color::BRIGHT_WHITE,
};

inline constexpr size_t kBaseColorCount = 8;

template <typename R>
constexpr bool contains(const R& values, uint32_t tok)
{
    for (auto v : values)
        if (static_cast<uint32_t>(v) == tok)
            return true;
    return false;
}
}
}

#endif // ELEMENT_SCHEMA_HPP
