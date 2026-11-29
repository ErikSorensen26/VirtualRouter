// ElementSchema.gen.hpp

#ifndef ELEMENT_SCHEMA_GEN_HPP_
#define ELEMENT_SCHEMA_GEN_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include "utils/TokenHash.hpp"

namespace show
{
enum class Attr : uint32_t
{
    IF = "if"_tok,
    UNLESS = "unless"_tok,
    IF_CMD = "if-cmd"_tok,
    UNLESS_CMD = "unless-cmd"_tok,
    CMD = "cmd"_tok,
    COLOR = "color"_tok,
    LABEL = "label"_tok,
    INDENT = "indent"_tok,
    CENTER = "center"_tok,
    COUNT = "count"_tok,
    WIDTH = "width"_tok,
    INDENTED = "indented"_tok,
    LINENO = "lineno"_tok,
    LINENO_WIDTH = "lineno-width"_tok,
    SEP = "sep"_tok,
    SEP_FIRST = "sep-first"_tok,
    VALUE_COL = "value-col"_tok,
    KEY_WIDTH = "key-width"_tok,
    GAP = "gap"_tok,
    BLANK_BEFORE = "blank-before"_tok,
    BLANK_AFTER = "blank-after"_tok,
    ON_EMPTY = "on-empty"_tok,
    EMPTY_TEXT = "empty-text"_tok,
    BY = "by"_tok,
    ABS = "abs"_tok,
    NO_HEADER = "no-header"_tok,
    HEADER_WHEN_EMPTY = "header-when-empty"_tok,
    HEADER_OVER_PREFIX = "header-over-prefix"_tok,
    FIT = "fit"_tok,
    PREFIX = "prefix"_tok,
    SUFFIX_GAP = "suffix-gap"_tok,
    FILL = "fill"_tok,
    JOINT = "joint"_tok,
    GAP_FILL = "gap-fill"_tok,
    HEADING = "heading"_tok,
    INLINE = "inline"_tok,
    VERTICAL = "vertical"_tok,
    PER_LINE = "per-line"_tok,
    CONT = "cont"_tok,
    HEADING_ALONE = "heading-alone"_tok,
    ALIGN_CODES = "align-codes"_tok,
    TRAILING_JOINER = "trailing-joiner"_tok,
    KEEP_HEADING_IF_EMPTY = "keep-heading-if-empty"_tok,
    WRAP_OPEN = "wrap-open"_tok,
    WRAP_CLOSE = "wrap-close"_tok,
    IN = "in"_tok,
    NAME = "name"_tok,
    COL = "col"_tok,
    STYLE = "style"_tok,
    DIGITS = "digits"_tok,
    UPPER = "upper"_tok,
    PRECISION = "precision"_tok,
    DOT = "dot"_tok,
    KEY = "key"_tok,
    TITLE = "title"_tok,
    ALIGN = "align"_tok,
    H_ALIGN = "h-align"_tok,
    W = "w"_tok,
    MIN = "min"_tok,
    MAX = "max"_tok,
    WRAP = "wrap"_tok,
    TRUNCATE = "truncate"_tok,
    ELLIPSIS = "ellipsis"_tok,
    HEADER_COUNTS = "header-counts"_tok,
    CODE = "code"_tok
};

enum class Color : uint32_t
{
    BLACK = "BLACK"_tok,
    RED = "RED"_tok,
    GREEN = "GREEN"_tok,
    YELLOW = "YELLOW"_tok,
    BLUE = "BLUE"_tok,
    MAGENTA = "MAGENTA"_tok,
    CYAN = "CYAN"_tok,
    WHITE = "WHITE"_tok,
    BRIGHT_BLACK = "BRIGHT_BLACK"_tok,
    BRIGHT_RED = "BRIGHT_RED"_tok,
    BRIGHT_GREEN = "BRIGHT_GREEN"_tok,
    BRIGHT_YELLOW = "BRIGHT_YELLOW"_tok,
    BRIGHT_BLUE = "BRIGHT_BLUE"_tok,
    BRIGHT_MAGENTA = "BRIGHT_MAGENTA"_tok,
    BRIGHT_CYAN = "BRIGHT_CYAN"_tok,
    BRIGHT_WHITE = "BRIGHT_WHITE"_tok
};

enum class BaseColor : uint32_t
{
    BLACK = "BLACK"_tok,
    RED = "RED"_tok,
    GREEN = "GREEN"_tok,
    YELLOW = "YELLOW"_tok,
    BLUE = "BLUE"_tok,
    MAGENTA = "MAGENTA"_tok,
    CYAN = "CYAN"_tok,
    WHITE = "WHITE"_tok
};

enum class Align : uint32_t
{
    LEFT = "left"_tok,
    RIGHT = "right"_tok,
    CENTER = "center"_tok
};

enum class HeadAlign : uint32_t
{
    LEFT = "left"_tok,
    RIGHT = "right"_tok,
    CENTER = "center"_tok,
    TOP = "top"_tok,
    BOTTOM = "bottom"_tok,
    LEFT_TOP = "left top"_tok,
    LEFT_BOTTOM = "left bottom"_tok,
    RIGHT_TOP = "right top"_tok,
    RIGHT_BOTTOM = "right bottom"_tok,
    CENTER_TOP = "center top"_tok,
    CENTER_BOTTOM = "center bottom"_tok
};

enum class DurationStyle : uint32_t
{
    HMS = "hms"_tok,
    SHORT = "short"_tok,
    UPTIME = "uptime"_tok,
    LONG = "long"_tok,
    SPARSE = "sparse"_tok
};

enum class WidthKeyword : uint32_t
{
    TERM = "$TERM"_tok,
    TABLE = "$TABLE"_tok
};

enum class TableSep : uint32_t
{
    DASH = "dash"_tok,
    PLUS = "plus"_tok,
    CUSTOM = "custom"_tok
};

enum class OnEmpty : uint32_t
{
    KEEP = "keep"_tok,
    DROP = "drop"_tok
};

enum class ElementType : uint32_t
{
    // document
    SHOW = "show"_tok,

    // block nodes
    LINE = "line"_tok,
    PROSE = "prose"_tok,
    BLANK = "blank"_tok,
    SEP = "sep"_tok,
    RAW = "raw"_tok,
    KV = "kv"_tok,
    SECTION = "section"_tok,
    INDENT = "indent"_tok,
    TABLE = "table"_tok,
    LEGEND = "legend"_tok,
    REPEAT = "repeat"_tok,
    LIST = "list"_tok,
    DEFINE = "define"_tok,
    USE = "use"_tok,

    // inline nodes
    SPAN = "span"_tok,
    B = "b"_tok,
    UP = "up"_tok,
    BT = "bt"_tok,
    QUOTED = "quoted"_tok,
    PAREN = "paren"_tok,
    BRACKET = "bracket"_tok,
    GROUP = "group"_tok,
    JOIN = "join"_tok,
    LINES = "lines"_tok,
    PAD = "pad"_tok,
    RJUST = "rjust"_tok,
    CENTER = "center"_tok,
    TAB = "tab"_tok,
    DURATION = "duration"_tok,
    X = "x"_tok,
    ZPAD = "zpad"_tok,
    FIXED = "fixed"_tok,
    PCT = "pct"_tok,
    ASN = "asn"_tok,
    COMMUNITY = "community"_tok,

    // children
    HANG = "hang"_tok,
    KV_E = "kv/e"_tok,
    TITLE = "title"_tok,
    THEAD = "thead"_tok,
    COL = "col"_tok,
    TGROUP = "tgroup"_tok,
    ROWS = "rows"_tok,
    ROW = "row"_tok,
    EMPTY = "empty"_tok,
    LEGEND_E = "legend/e"_tok,
    BREAK = "break"_tok,
    SKIP = "skip"_tok,
    PREFIX = "prefix"_tok,
    CELL = "cell"_tok,
    SUFFIX = "suffix"_tok,
    DETAIL = "detail"_tok,

    // a run of text between elements; not an XML element
    TEXT = "#text"_tok
};

constexpr std::string_view attrName(Attr a)
{
    switch (a)
    {
        case Attr::IF: return "if";
        case Attr::UNLESS: return "unless";
        case Attr::IF_CMD: return "if-cmd";
        case Attr::UNLESS_CMD: return "unless-cmd";
        case Attr::CMD: return "cmd";
        case Attr::COLOR: return "color";
        case Attr::LABEL: return "label";
        case Attr::INDENT: return "indent";
        case Attr::CENTER: return "center";
        case Attr::COUNT: return "count";
        case Attr::WIDTH: return "width";
        case Attr::INDENTED: return "indented";
        case Attr::LINENO: return "lineno";
        case Attr::LINENO_WIDTH: return "lineno-width";
        case Attr::SEP: return "sep";
        case Attr::SEP_FIRST: return "sep-first";
        case Attr::VALUE_COL: return "value-col";
        case Attr::KEY_WIDTH: return "key-width";
        case Attr::GAP: return "gap";
        case Attr::BLANK_BEFORE: return "blank-before";
        case Attr::BLANK_AFTER: return "blank-after";
        case Attr::ON_EMPTY: return "on-empty";
        case Attr::EMPTY_TEXT: return "empty-text";
        case Attr::BY: return "by";
        case Attr::ABS: return "abs";
        case Attr::NO_HEADER: return "no-header";
        case Attr::HEADER_WHEN_EMPTY: return "header-when-empty";
        case Attr::HEADER_OVER_PREFIX: return "header-over-prefix";
        case Attr::FIT: return "fit";
        case Attr::PREFIX: return "prefix";
        case Attr::SUFFIX_GAP: return "suffix-gap";
        case Attr::FILL: return "fill";
        case Attr::JOINT: return "joint";
        case Attr::GAP_FILL: return "gap-fill";
        case Attr::HEADING: return "heading";
        case Attr::INLINE: return "inline";
        case Attr::VERTICAL: return "vertical";
        case Attr::PER_LINE: return "per-line";
        case Attr::CONT: return "cont";
        case Attr::HEADING_ALONE: return "heading-alone";
        case Attr::ALIGN_CODES: return "align-codes";
        case Attr::TRAILING_JOINER: return "trailing-joiner";
        case Attr::KEEP_HEADING_IF_EMPTY: return "keep-heading-if-empty";
        case Attr::WRAP_OPEN: return "wrap-open";
        case Attr::WRAP_CLOSE: return "wrap-close";
        case Attr::IN: return "in";
        case Attr::NAME: return "name";
        case Attr::COL: return "col";
        case Attr::STYLE: return "style";
        case Attr::DIGITS: return "digits";
        case Attr::UPPER: return "upper";
        case Attr::PRECISION: return "precision";
        case Attr::DOT: return "dot";
        case Attr::KEY: return "key";
        case Attr::TITLE: return "title";
        case Attr::ALIGN: return "align";
        case Attr::H_ALIGN: return "h-align";
        case Attr::W: return "w";
        case Attr::MIN: return "min";
        case Attr::MAX: return "max";
        case Attr::WRAP: return "wrap";
        case Attr::TRUNCATE: return "truncate";
        case Attr::ELLIPSIS: return "ellipsis";
        case Attr::HEADER_COUNTS: return "header-counts";
        case Attr::CODE: return "code";
    }
    return {};
}

enum class Kind : uint8_t
{
    BOOL,
    COUNT,
    POSITIVE,
    TEXT,
    NCNAME,
    EXPR,
    SHOW_LIST,
    CMD_PATH,
    CMD_EXPR,
    JSON_KEY,
    COLOR,
    BASE_COLOR,
    ALIGN,
    HEAD_ALIGN,
    DURATION_STYLE,
    WIDTH,
    TABLE_SEP,
    ON_EMPTY,
    CHAR
};

namespace group
{
enum : uint8_t
{
    COND = 1,
    SELECT = 2,
    STYLE = 4,
    JSON = 8,
    INDENT = 16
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
    ElementType type;
    std::string_view name;
    uint8_t groups;
    uint8_t content;
    std::span<const ElementType> children;
};

struct AttrSpec
{
    ElementType element;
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

namespace tables
{
using namespace group;
using namespace content;

constexpr ElementSpec node(
    ElementType type, std::string_view name, uint8_t groups,
    uint8_t content = 0, std::span<const ElementType> children = {})
{
    return {type, name, groups, content, children};
}

constexpr AttrSpec opt(ElementType e, Attr k, Kind kind)
{
    return {e, k, kind, false, std::nullopt};
}

constexpr AttrSpec req(ElementType e, Attr k, Kind kind)
{
    return {e, k, kind, true, std::nullopt};
}

constexpr AttrSpec dflt(ElementType e, Attr k, Kind kind, std::string_view text)
{
    return {e, k, kind, false, text};
}

// Children a node names explicitly
inline constexpr std::array kLineKids{ElementType::HANG};
inline constexpr std::array kProseKids{ElementType::HANG};
inline constexpr std::array kKvKids{ElementType::KV_E, ElementType::LINE};
inline constexpr std::array kSectionKids{ElementType::TITLE};
inline constexpr std::array kTableKids{ElementType::THEAD, ElementType::COL, ElementType::TGROUP, ElementType::ROWS, ElementType::ROW, ElementType::EMPTY};
inline constexpr std::array kLegendKids{ElementType::LEGEND_E, ElementType::BREAK};
inline constexpr std::array kRepeatKids{ElementType::SKIP, ElementType::EMPTY};
inline constexpr std::array kListKids{ElementType::SKIP};
inline constexpr std::array kTgroupKids{ElementType::COL, ElementType::TGROUP};
inline constexpr std::array kRowsKids{ElementType::SKIP, ElementType::PREFIX, ElementType::CELL, ElementType::SUFFIX, ElementType::DETAIL};
inline constexpr std::array kRowKids{ElementType::PREFIX, ElementType::CELL, ElementType::SUFFIX, ElementType::DETAIL};

inline constexpr ElementSpec kElements[] =
{
    // document
    node(ElementType::SHOW, "show", 0, BLOCK),

    // block nodes
    node(ElementType::LINE, "line", COND | SELECT | STYLE | INDENT, INLINE, kLineKids),
    node(ElementType::PROSE, "prose", COND | SELECT | STYLE | INDENT, INLINE, kProseKids),
    node(ElementType::BLANK, "blank", COND | SELECT),
    node(ElementType::SEP, "sep", COND | SELECT | STYLE | INDENT, TEXT),
    node(ElementType::RAW, "raw", COND | SELECT | STYLE | JSON, TEXT),
    node(ElementType::KV, "kv", COND | SELECT | INDENT, 0, kKvKids),
    node(ElementType::SECTION, "section", COND | SELECT | JSON, BLOCK, kSectionKids),
    node(ElementType::INDENT, "indent", COND | SELECT, BLOCK),
    node(ElementType::TABLE, "table", COND | SELECT | INDENT, 0, kTableKids),
    node(ElementType::LEGEND, "legend", COND | SELECT | INDENT, 0, kLegendKids),
    node(ElementType::REPEAT, "repeat", COND | SELECT | INDENT, BLOCK, kRepeatKids),
    node(ElementType::LIST, "list", COND | SELECT | STYLE | INDENT, INLINE, kListKids),
    node(ElementType::DEFINE, "define", 0, BLOCK),
    node(ElementType::USE, "use", COND | SELECT),

    // inline nodes
    node(ElementType::SPAN, "span", COND | STYLE | JSON, INLINE),
    node(ElementType::B, "b", COND | STYLE | JSON, INLINE),
    node(ElementType::UP, "up", COND | STYLE | JSON, INLINE),
    node(ElementType::BT, "bt", COND | JSON, INLINE),
    node(ElementType::QUOTED, "quoted", COND | STYLE | JSON, INLINE),
    node(ElementType::PAREN, "paren", COND | STYLE | JSON, INLINE),
    node(ElementType::BRACKET, "bracket", COND | STYLE | JSON, INLINE),
    node(ElementType::GROUP, "group", COND | STYLE | JSON, INLINE),
    node(ElementType::JOIN, "join", COND | STYLE | JSON, INLINE),
    node(ElementType::LINES, "lines", COND | STYLE | JSON, INLINE),
    node(ElementType::PAD, "pad", COND | STYLE | JSON, INLINE),
    node(ElementType::RJUST, "rjust", COND | STYLE | JSON, INLINE),
    node(ElementType::CENTER, "center", COND | STYLE | JSON, INLINE),
    node(ElementType::TAB, "tab", COND),
    node(ElementType::DURATION, "duration", COND | STYLE | JSON, TEXT),
    node(ElementType::X, "x", COND | STYLE | JSON, TEXT),
    node(ElementType::ZPAD, "zpad", COND | STYLE | JSON, TEXT),
    node(ElementType::FIXED, "fixed", COND | STYLE | JSON, TEXT),
    node(ElementType::PCT, "pct", COND | STYLE | JSON, TEXT),
    node(ElementType::ASN, "asn", COND | STYLE | JSON, TEXT),
    node(ElementType::COMMUNITY, "community", COND | STYLE | JSON, TEXT),

    // children
    node(ElementType::HANG, "hang", 0),
    node(ElementType::KV_E, "kv/e", COND | SELECT | STYLE, INLINE),
    node(ElementType::TITLE, "title", COND | STYLE, INLINE),
    node(ElementType::THEAD, "thead", COND | STYLE, INLINE),
    node(ElementType::COL, "col", COND),
    node(ElementType::TGROUP, "tgroup", COND, 0, kTgroupKids),
    node(ElementType::ROWS, "rows", COND, 0, kRowsKids),
    node(ElementType::ROW, "row", COND | JSON, 0, kRowKids),
    node(ElementType::EMPTY, "empty", 0, BLOCK),
    node(ElementType::LEGEND_E, "legend/e", COND | SELECT | STYLE, INLINE),
    node(ElementType::BREAK, "break", COND),
    node(ElementType::SKIP, "skip", COND),
    node(ElementType::PREFIX, "prefix", COND | STYLE, INLINE),
    node(ElementType::CELL, "cell", COND | STYLE, INLINE),
    node(ElementType::SUFFIX, "suffix", COND | STYLE, INLINE),
    node(ElementType::DETAIL, "detail", COND | STYLE | INDENT, INLINE),
};

inline constexpr GroupAttrSpec kGroupAttrs[] =
{
    {COND, Attr::IF, Kind::EXPR},
    {COND, Attr::UNLESS, Kind::EXPR},
    {COND, Attr::IF_CMD, Kind::CMD_EXPR},
    {COND, Attr::UNLESS_CMD, Kind::CMD_EXPR},
    {SELECT, Attr::CMD, Kind::CMD_PATH},
    {STYLE, Attr::COLOR, Kind::COLOR},
    {JSON, Attr::LABEL, Kind::JSON_KEY},
    {INDENT, Attr::INDENT, Kind::COUNT}
};

inline constexpr AttrSpec kAttrs[] =
{
    // line
    opt(ElementType::LINE, Attr::CENTER, Kind::COUNT),

    // blank
    dflt(ElementType::BLANK, Attr::COUNT, Kind::POSITIVE, "1"),

    // sep
    req(ElementType::SEP, Attr::WIDTH, Kind::WIDTH),

    // raw
    dflt(ElementType::RAW, Attr::INDENTED, Kind::BOOL, "false"),
    opt(ElementType::RAW, Attr::LINENO, Kind::SHOW_LIST),
    dflt(ElementType::RAW, Attr::LINENO_WIDTH, Kind::POSITIVE, "3"),

    // kv
    opt(ElementType::KV, Attr::SEP, Kind::TEXT),
    dflt(ElementType::KV, Attr::SEP_FIRST, Kind::BOOL, "false"),
    opt(ElementType::KV, Attr::VALUE_COL, Kind::COUNT),
    opt(ElementType::KV, Attr::KEY_WIDTH, Kind::COUNT),
    dflt(ElementType::KV, Attr::GAP, Kind::COUNT, "1"),

    // section
    dflt(ElementType::SECTION, Attr::INDENT, Kind::COUNT, "2"),
    dflt(ElementType::SECTION, Attr::BLANK_BEFORE, Kind::BOOL, "false"),
    dflt(ElementType::SECTION, Attr::BLANK_AFTER, Kind::BOOL, "false"),
    dflt(ElementType::SECTION, Attr::ON_EMPTY, Kind::ON_EMPTY, "keep"),
    opt(ElementType::SECTION, Attr::EMPTY_TEXT, Kind::TEXT),

    // indent
    opt(ElementType::INDENT, Attr::BY, Kind::COUNT),
    opt(ElementType::INDENT, Attr::ABS, Kind::COUNT),

    // table
    opt(ElementType::TABLE, Attr::LABEL, Kind::JSON_KEY),
    dflt(ElementType::TABLE, Attr::NO_HEADER, Kind::BOOL, "false"),
    dflt(ElementType::TABLE, Attr::HEADER_WHEN_EMPTY, Kind::BOOL, "true"),
    dflt(ElementType::TABLE, Attr::HEADER_OVER_PREFIX, Kind::BOOL, "false"),
    dflt(ElementType::TABLE, Attr::FIT, Kind::BOOL, "true"),
    dflt(ElementType::TABLE, Attr::GAP, Kind::COUNT, "1"),
    dflt(ElementType::TABLE, Attr::PREFIX, Kind::COUNT, "0"),
    dflt(ElementType::TABLE, Attr::SUFFIX_GAP, Kind::COUNT, "1"),
    opt(ElementType::TABLE, Attr::SEP, Kind::TABLE_SEP),
    dflt(ElementType::TABLE, Attr::FILL, Kind::CHAR, "-"),
    opt(ElementType::TABLE, Attr::JOINT, Kind::TEXT),
    opt(ElementType::TABLE, Attr::GAP_FILL, Kind::CHAR),

    // legend
    req(ElementType::LEGEND, Attr::HEADING, Kind::TEXT),
    opt(ElementType::LEGEND, Attr::INLINE, Kind::TEXT),
    dflt(ElementType::LEGEND, Attr::VERTICAL, Kind::BOOL, "false"),
    dflt(ElementType::LEGEND, Attr::SEP, Kind::TEXT, " - "),
    dflt(ElementType::LEGEND, Attr::PER_LINE, Kind::COUNT, "0"),
    opt(ElementType::LEGEND, Attr::CONT, Kind::COUNT),
    dflt(ElementType::LEGEND, Attr::HEADING_ALONE, Kind::BOOL, "false"),
    dflt(ElementType::LEGEND, Attr::ALIGN_CODES, Kind::BOOL, "false"),
    dflt(ElementType::LEGEND, Attr::TRAILING_JOINER, Kind::BOOL, "false"),
    dflt(ElementType::LEGEND, Attr::KEEP_HEADING_IF_EMPTY, Kind::BOOL, "false"),
    opt(ElementType::LEGEND, Attr::WRAP_OPEN, Kind::TEXT),
    opt(ElementType::LEGEND, Attr::WRAP_CLOSE, Kind::TEXT),

    // repeat
    req(ElementType::REPEAT, Attr::IN, Kind::EXPR),
    opt(ElementType::REPEAT, Attr::LABEL, Kind::JSON_KEY),

    // list
    req(ElementType::LIST, Attr::IN, Kind::EXPR),
    opt(ElementType::LIST, Attr::LABEL, Kind::JSON_KEY),

    // show
    req(ElementType::SHOW, Attr::NAME, Kind::NCNAME),

    // define
    req(ElementType::DEFINE, Attr::NAME, Kind::NCNAME),

    // use
    req(ElementType::USE, Attr::NAME, Kind::NCNAME),

    // bt
    req(ElementType::BT, Attr::COLOR, Kind::BASE_COLOR),

    // group
    req(ElementType::GROUP, Attr::SEP, Kind::TEXT),

    // join
    req(ElementType::JOIN, Attr::IN, Kind::EXPR),
    req(ElementType::JOIN, Attr::SEP, Kind::TEXT),
    opt(ElementType::JOIN, Attr::PER_LINE, Kind::POSITIVE),

    // lines
    opt(ElementType::LINES, Attr::IN, Kind::EXPR),

    // pad
    req(ElementType::PAD, Attr::WIDTH, Kind::COUNT),

    // rjust
    req(ElementType::RJUST, Attr::WIDTH, Kind::COUNT),

    // center
    req(ElementType::CENTER, Attr::WIDTH, Kind::COUNT),

    // tab
    req(ElementType::TAB, Attr::COL, Kind::COUNT),

    // duration
    req(ElementType::DURATION, Attr::STYLE, Kind::DURATION_STYLE),

    // x
    dflt(ElementType::X, Attr::DIGITS, Kind::COUNT, "0"),
    dflt(ElementType::X, Attr::PREFIX, Kind::BOOL, "true"),
    dflt(ElementType::X, Attr::UPPER, Kind::BOOL, "false"),

    // zpad
    req(ElementType::ZPAD, Attr::WIDTH, Kind::COUNT),

    // fixed
    req(ElementType::FIXED, Attr::PRECISION, Kind::COUNT),

    // pct
    dflt(ElementType::PCT, Attr::PRECISION, Kind::COUNT, "0"),

    // asn
    dflt(ElementType::ASN, Attr::DOT, Kind::BOOL, "false"),

    // kv/e
    req(ElementType::KV_E, Attr::KEY, Kind::TEXT),
    opt(ElementType::KV_E, Attr::LABEL, Kind::JSON_KEY),
    opt(ElementType::KV_E, Attr::SEP, Kind::TEXT),

    // col
    opt(ElementType::COL, Attr::LABEL, Kind::JSON_KEY),
    opt(ElementType::COL, Attr::TITLE, Kind::TEXT),
    dflt(ElementType::COL, Attr::ALIGN, Kind::ALIGN, "left"),
    opt(ElementType::COL, Attr::H_ALIGN, Kind::HEAD_ALIGN),
    opt(ElementType::COL, Attr::W, Kind::COUNT),
    opt(ElementType::COL, Attr::MIN, Kind::COUNT),
    opt(ElementType::COL, Attr::MAX, Kind::COUNT),
    opt(ElementType::COL, Attr::GAP, Kind::COUNT),
    opt(ElementType::COL, Attr::CONT, Kind::COUNT),
    dflt(ElementType::COL, Attr::WRAP, Kind::BOOL, "false"),
    dflt(ElementType::COL, Attr::TRUNCATE, Kind::BOOL, "false"),
    dflt(ElementType::COL, Attr::ELLIPSIS, Kind::BOOL, "false"),
    dflt(ElementType::COL, Attr::HEADER_COUNTS, Kind::BOOL, "true"),

    // tgroup
    req(ElementType::TGROUP, Attr::TITLE, Kind::TEXT),
    dflt(ElementType::TGROUP, Attr::ALIGN, Kind::ALIGN, "left"),

    // rows
    req(ElementType::ROWS, Attr::IN, Kind::EXPR),

    // legend/e
    req(ElementType::LEGEND_E, Attr::CODE, Kind::TEXT),
};
}

constexpr bool isBlock(ElementType t)
{
    switch (t)
    {
        case ElementType::LINE:
        case ElementType::PROSE:
        case ElementType::BLANK:
        case ElementType::SEP:
        case ElementType::RAW:
        case ElementType::KV:
        case ElementType::SECTION:
        case ElementType::INDENT:
        case ElementType::TABLE:
        case ElementType::LEGEND:
        case ElementType::REPEAT:
        case ElementType::LIST:
        case ElementType::DEFINE:
        case ElementType::USE:
            return true;
        default:
            return false;
    }
}

constexpr bool isInline(ElementType t)
{
    switch (t)
    {
        case ElementType::SPAN:
        case ElementType::B:
        case ElementType::UP:
        case ElementType::BT:
        case ElementType::QUOTED:
        case ElementType::PAREN:
        case ElementType::BRACKET:
        case ElementType::GROUP:
        case ElementType::JOIN:
        case ElementType::LINES:
        case ElementType::PAD:
        case ElementType::RJUST:
        case ElementType::CENTER:
        case ElementType::TAB:
        case ElementType::DURATION:
        case ElementType::X:
        case ElementType::ZPAD:
        case ElementType::FIXED:
        case ElementType::PCT:
        case ElementType::ASN:
        case ElementType::COMMUNITY:
            return true;
        default:
            return false;
    }
}

namespace domain
{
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
    Color::BRIGHT_WHITE
};

inline constexpr std::array kBaseColor =
{
    BaseColor::BLACK,
    BaseColor::RED,
    BaseColor::GREEN,
    BaseColor::YELLOW,
    BaseColor::BLUE,
    BaseColor::MAGENTA,
    BaseColor::CYAN,
    BaseColor::WHITE
};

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

inline constexpr std::array kDurationStyle =
{
    DurationStyle::HMS,
    DurationStyle::SHORT,
    DurationStyle::UPTIME,
    DurationStyle::LONG,
    DurationStyle::SPARSE
};

inline constexpr std::array kWidthKeyword =
{
    WidthKeyword::TERM,
    WidthKeyword::TABLE
};

inline constexpr std::array kTableSep =
{
    TableSep::DASH,
    TableSep::PLUS,
    TableSep::CUSTOM
};

inline constexpr std::array kOnEmpty =
{
    OnEmpty::KEEP,
    OnEmpty::DROP
};
}
}

#endif // ELEMENT_SCHEMA_GEN_HPP_
