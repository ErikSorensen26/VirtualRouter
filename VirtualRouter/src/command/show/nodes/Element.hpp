/**
 * TODO add doxy comment
 */

#ifndef ELEMENT_HPP
#define ELEMENT_HPP

#include <cstdint>
#include <string_view>
#include "utils/TokenHash.hpp"

namespace show
{

// Every attribute name in the show schema, as enumerator and spelling.
#define SHOW_ATTR_LIST(X) \
    X(SHOW,                  "show") \
    X(IF,                    "if") \
    X(UNLESS,                "unless") \
    X(COLOR,                 "color") \
    X(LABEL,                 "label") \
    X(INDENT,                "indent") \
    X(CENTER,                "center") \
    X(COUNT,                 "count") \
    X(WIDTH,                 "width") \
    X(INDENTED,              "indented") \
    X(LINENO,                "lineno") \
    X(LINENO_WIDTH,          "lineno-width") \
    X(SEP,                   "sep") \
    X(SEP_FIRST,             "sep-first") \
    X(VALUE_COL,             "value-col") \
    X(KEY_WIDTH,             "key-width") \
    X(GAP,                   "gap") \
    X(BLANK_BEFORE,          "blank-before") \
    X(BLANK_AFTER,           "blank-after") \
    X(ON_EMPTY,              "on-empty") \
    X(EMPTY_TEXT,            "empty-text") \
    X(BY,                    "by") \
    X(ABS,                   "abs") \
    X(NO_HEADER,             "no-header") \
    X(HEADER_WHEN_EMPTY,     "header-when-empty") \
    X(HEADER_OVER_PREFIX,    "header-over-prefix") \
    X(FIT,                   "fit") \
    X(PREFIX,                "prefix") \
    X(SUFFIX_GAP,            "suffix-gap") \
    X(FILL,                  "fill") \
    X(JOINT,                 "joint") \
    X(GAP_FILL,              "gap-fill") \
    X(HEADING,               "heading") \
    X(INLINE,                "inline") \
    X(VERTICAL,              "vertical") \
    X(PER_LINE,              "per-line") \
    X(CONT,                  "cont") \
    X(HEADING_ALONE,         "heading-alone") \
    X(ALIGN_CODES,           "align-codes") \
    X(TRAILING_JOINER,       "trailing-joiner") \
    X(KEEP_HEADING_IF_EMPTY, "keep-heading-if-empty") \
    X(WRAP_OPEN,             "wrap-open") \
    X(WRAP_CLOSE,            "wrap-close") \
    X(IN,                    "in") \
    X(NAME,                  "name") \
    X(KEY,                   "key") \
    X(CODE,                  "code") \
    X(TITLE,                 "title") \
    X(ALIGN,                 "align") \
    X(H_ALIGN,               "h-align") \
    X(W,                     "w") \
    X(MIN,                   "min") \
    X(MAX,                   "max") \
    X(WRAP,                  "wrap") \
    X(TRUNCATE,              "truncate") \
    X(ELLIPSIS,              "ellipsis") \
    X(HEADER_COUNTS,         "header-counts") \
    X(STYLE,                 "style") \
    X(DIGITS,                "digits") \
    X(UPPER,                 "upper") \
    X(PRECISION,             "precision") \
    X(DOT,                   "dot") \
    X(COL,                   "col")

enum class Attr : uint32_t
{
#define SHOW_ATTR_ENUM(NAME, TEXT) NAME = utils::tokenHash(TEXT),
    SHOW_ATTR_LIST(SHOW_ATTR_ENUM)
#undef SHOW_ATTR_ENUM
};

/// @brief The spelling of @p a as written in a format; empty for a value that is not an attribute.
constexpr std::string_view attrName(Attr a)
{
    switch (a)
    {
#define SHOW_ATTR_NAME(NAME, TEXT) case Attr::NAME: return TEXT;
        SHOW_ATTR_LIST(SHOW_ATTR_NAME)
#undef SHOW_ATTR_NAME
    }
    return {};
}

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

enum class OnEmpty : uint32_t
{
    KEEP = "keep"_tok,
    DROP = "drop"_tok
};
 
enum class TableSep : uint32_t
{
    DASH = "dash"_tok,
    PLUS = "plus"_tok,
    CUSTOM = "custom"_tok
};
 
enum class WidthKeyword : uint32_t
{
    TERM = "$TERM"_tok,
    TABLE = "$TABLE"_tok
};
 
enum class DurationStyle : uint32_t
{
    HMS = "hms"_tok,
    SHORT = "short"_tok,
    UPTIME = "uptime"_tok,
    LONG = "long"_tok,
    SPARSE = "sparse"_tok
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
 
enum class Form : uint8_t
{
    LITERAL,
    KEYWORD,
    EXPR
};
 
struct Element
{
    enum class Type : uint32_t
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
        FRAGMENT = "fragment"_tok,
 
        // block children
        KV_E = "kv/e"_tok,
        LEGEND_E = "legend/e"_tok,
        BREAK = "break"_tok,
        TITLE = "title"_tok,
        EMPTY = "empty"_tok,
        SKIP = "skip"_tok,
 
        // table children
        THEAD = "thead"_tok,
        COL = "col"_tok,
        TGROUP = "tgroup"_tok,
        ROWS = "rows"_tok,
        ROW = "row"_tok,
        PREFIX = "prefix"_tok,
        SUFFIX = "suffix"_tok,
        CELL = "cell"_tok,
        DETAIL = "detail"_tok,
 
        // inline nodes
        SPAN = "span"_tok,
        B = "b"_tok,
        UP = "up"_tok,
        QUOTED = "quoted"_tok,
        PAREN = "paren"_tok,
        BRACKET = "bracket"_tok,
        BT = "bt"_tok,
        GROUP = "group"_tok,
        JOIN = "join"_tok,
        LINES = "lines"_tok,
        PAD = "pad"_tok,
        RJUST = "rjust"_tok,
        CENTER = "center"_tok,
        TAB = "tab"_tok,
        HANG = "hang"_tok,
 
        // leaf formatters
        COMMUNITY = "community"_tok,
        DURATION = "duration"_tok,
        X = "x"_tok,
        ZPAD = "zpad"_tok,
        FIXED = "fixed"_tok,
        PCT = "pct"_tok,
        ASN = "asn"_tok,

        // A run of text between elements; not an XML element, see Element::text
        TEXT = "#text"_tok
    };

    static constexpr uint32_t STR_NONE = 0xFFFFFFFFu;
 
    Type type;
    uint32_t attrOff = 0;      ///< First attribute in the attribute section.
    uint32_t childOff = 0;     ///< First child in the element section; children are contiguous.
    uint32_t text = STR_NONE;  ///< Interned text of a TEXT run or a text-only element.
    uint16_t attrSiz = 0;
    uint16_t childSiz = 0;
};

/// @brief One attribute, decoded: a KEYWORD is its token hash, an EXPR the interned body, a LITERAL a number or a string id per the schema's Kind.
struct Attribute
{
    uint32_t key;
    uint32_t value;
    Form form;
    uint8_t reserved[3] = {}; ///< Zeroed so identical attributes are identical bytes.

    constexpr bool is(Attr a) const
    {
        return key == static_cast<uint32_t>(a);
    }
};

/// @brief One compiled show format; sorted by nameHash for a binary search, nameId kept to confirm the match.
struct Format
{
    uint32_t nameHash;
    uint32_t nameId;
    uint32_t root;
};

static_assert(sizeof(Element) == 20);
static_assert(sizeof(Attribute) == 12);
static_assert(sizeof(Format) == 12);
}

#endif
