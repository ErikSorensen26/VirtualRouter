// ShowInterpreter.cpp

#include "ShowInterpreter.h"

#include <charconv>
#include <chrono>

#include "command/show/nodes/CmdCondition.h"
#include "command/show/nodes/ElementSchema.hpp"
#include "utils/TokenHash.hpp"
#include "utils/Time.h"
#include "ShowEngine.h"

namespace show
{
static cli::Color terminalColor(uint32_t hash)
{
    switch (static_cast<Color>(hash))
    {
        case Color::BLACK: return cli::Color::BLACK;
        case Color::RED: return cli::Color::RED;
        case Color::GREEN: return cli::Color::GREEN;
        case Color::YELLOW: return cli::Color::YELLOW;
        case Color::BLUE: return cli::Color::BLUE;
        case Color::MAGENTA: return cli::Color::MAGENTA;
        case Color::CYAN: return cli::Color::CYAN;
        case Color::WHITE: return cli::Color::WHITE;
        case Color::BRIGHT_BLACK: return cli::Color::BRIGHT_BLACK;
        case Color::BRIGHT_RED: return cli::Color::BRIGHT_RED;
        case Color::BRIGHT_GREEN: return cli::Color::BRIGHT_GREEN;
        case Color::BRIGHT_YELLOW: return cli::Color::BRIGHT_YELLOW;
        case Color::BRIGHT_BLUE: return cli::Color::BRIGHT_BLUE;
        case Color::BRIGHT_MAGENTA: return cli::Color::BRIGHT_MAGENTA;
        case Color::BRIGHT_CYAN: return cli::Color::BRIGHT_CYAN;
        case Color::BRIGHT_WHITE: return cli::Color::BRIGHT_WHITE;
    }
    return cli::Color::NONE;
}

static formatter::Align engineAlign(uint32_t hash)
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
static formatter::ColSpec headAligned(formatter::ColSpec cs, uint32_t hash)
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

template <typename F>
size_t Interpreter::each(Node n, F&& body) const
{
    uint32_t scope = 0;
    const Value list = listOf(n, scope);

    size_t shown = 0;
    for (size_t i = 0; i < list.items.size(); ++i)
    {
        values.enter(scope, i, list.items[i]);
        if (!skipped(n))
        {
            body();
            ++shown;
        }
        values.leave();
    }
    return shown;
}

void Interpreter::render(Node root, std::span<const uint32_t> typed)
{
    words = typed;
    next = 0;
    unconsumed = 0;
    if (!root) return;
    settle(root);
    node(root);
}

void Interpreter::children(Node n)
{
    for (Node c : n) node(c);
}

void Interpreter::node(Node n)
{
    if (!visible(n)) return;

    // A matching cmd consumes its words; what is left selects among its descendants, and the words come back after.
    const WordsScope words(*this);
    if (const size_t len = matchLength(n))
    {
        next += len;
        unconsumed = next;
        settle(n);
    }

    switch (n.type())
    {
        case Element::Type::SECTION: section(n); break;
        case Element::Type::INDENT: indented(n); break;
        case Element::Type::LINE: textLine(n, false); break;
        case Element::Type::PROSE: textLine(n, true); break;
        case Element::Type::BLANK: out.blank(attrNumber(n, Attr::COUNT).value_or(1)); break;
        case Element::Type::SEP: separator(n); break;
        case Element::Type::RAW:
            if (const std::string_view label = literal(n, Attr::LABEL); !label.empty()) structure.entry(label, {}, n.text());
            out.raw(n.text(), attrFlag(n, Attr::INDENTED));
            break;
        case Element::Type::KV: kv(n); break;
        case Element::Type::LEGEND: legend(n); break;
        case Element::Type::TABLE: table(n); break;
        case Element::Type::REPEAT: repeat(n); break;
        case Element::Type::LIST: list(n); break;
        default: children(n); break;
    }
}

void Interpreter::indented(Node n)
{
    const size_t saved = out.indentPush(attrNumber(n, Attr::INDENT).value_or(2), attrFlag(n, Attr::ABS));
    children(n);
    out.indentPop(saved);
}

void Interpreter::textLine(Node n, bool prose)
{
    // A labelled element inside the line is a field of its own; only a line with none is recorded as free text.
    recordLabels = structure.active();
    labelsRecorded = 0;
    formatter::Composition c = compose(n);
    recordLabels = false;
    if (labelsRecorded == 0)
    {
        // A line that opens with "% " is the router refusing, not output: an API client reads it as an error.
        const std::string_view said = c.text.text();
        if (said.starts_with("% ")) structure.entry("error", {}, said.substr(2));
        else structure.line(said);
    }
    if (prose) out.prose(std::move(c));
    else out.line(std::move(c));
}

void Interpreter::separator(Node n)
{
    formatter::Width width(formatter::Width::Kind::TERMINAL);
    if (const Attribute* a = n.attribute(Attr::WIDTH))
    {
        if (a->form == Form::KEYWORD)
            width = formatter::Width(a->value == static_cast<uint32_t>(WidthKeyword::TABLE)
                                     ? formatter::Width::Kind::TABLE : formatter::Width::Kind::TERMINAL);
        else if (std::optional<uint32_t> w = attrNumber(n, Attr::WIDTH))
            width = formatter::Width(*w);
    }
    out.separator(n.text(), width);
}

void Interpreter::section(Node n)
{
    formatter::SectSpec spec = formatter::SectSpec{}.indent(attrNumber(n, Attr::INDENT).value_or(2));
    if (attrFlag(n, Attr::BLANK_BEFORE)) spec = spec.blankBefore();
    if (attrFlag(n, Attr::BLANK_AFTER)) spec = spec.blankAfter();
    if (std::string_view key = literal(n, Attr::LABEL); !key.empty()) spec = spec.key(key);

    if (std::string_view msg = literal(n, Attr::EMPTY_TEXT); !msg.empty())
        spec = spec.onEmpty(msg);
    else if (const Attribute* a = n.attribute(Attr::ON_EMPTY); a && a->value == static_cast<uint32_t>(OnEmpty::DROP))
        spec = spec.onEmptyDrop();

    std::optional<formatter::Composition> heading;
    for (Node c : n)
        if (c.type() == Element::Type::TITLE && visible(c)) { heading = compose(c); break; }

    const StructureRecorder::Scope shape = structure.section(literal(n, Attr::LABEL), heading ? heading->text.text() : std::string_view());

    const formatter::SectionState state = out.sectionBegin(spec, std::move(heading));
    for (Node c : n)
        if (c.type() != Element::Type::TITLE) node(c);
    out.sectionEnd(state);
}

void Interpreter::kv(Node n)
{
    formatter::KvSpec spec;
    if (std::optional<uint32_t> v = attrNumber(n, Attr::VALUE_COL)) spec = spec.valueCol(*v);
    if (std::optional<uint32_t> v = attrNumber(n, Attr::KEY_WIDTH)) spec = spec.keyWidth(*v);
    if (std::optional<uint32_t> v = attrNumber(n, Attr::GAP)) spec = spec.gap(*v);
    if (attrFlag(n, Attr::SEP_FIRST)) spec = spec.sepFirst();

    std::string_view sep = literal(n, Attr::SEP);
    if (sep.empty()) sep = ": ";

    const size_t saved = out.indentPush(attrNumber(n, Attr::INDENT).value_or(0), false);
    out.kvBlockBegin(spec);
    for (Node e : n)
        if (e.type() == Element::Type::KV_E && visible(e))
        {
            formatter::Composition value = compose(e);
            const std::string key = attrText(e, Attr::KEY);
            structure.entry(literal(e, Attr::LABEL), key, value.text.text());
            out.kv(key, sep, std::move(value));
        }
    out.kvBlockEnd();
    out.indentPop(saved);
}

void Interpreter::legend(Node n)
{
    formatter::LegendSpec spec;
    if (std::string_view s = literal(n, Attr::SEP); !s.empty()) spec = spec.sep(s);

    // inline is "true" for the default joiner, or the joiner itself; vertical wins when both are given.
    if (std::string_view j = literal(n, Attr::INLINE); !j.empty() && !attrFlag(n, Attr::VERTICAL))
        spec = (j == "true") ? spec.inlined() : spec.inlined(j);
    if (std::optional<uint32_t> v = attrNumber(n, Attr::PER_LINE); v && *v > 0) spec = spec.perLine(*v);
    if (std::optional<uint32_t> v = attrNumber(n, Attr::CONT)) spec = spec.cont(*v);
    if (attrFlag(n, Attr::HEADING_ALONE)) spec = spec.headingAlone();
    if (attrFlag(n, Attr::ALIGN_CODES)) spec = spec.alignCodes();
    if (attrFlag(n, Attr::TRAILING_JOINER)) spec = spec.trailingJoiner();
    if (attrFlag(n, Attr::KEEP_HEADING_IF_EMPTY)) spec = spec.keepHeadingIfEmpty();
    if (std::string_view open = literal(n, Attr::WRAP_OPEN), close = literal(n, Attr::WRAP_CLOSE); !open.empty() || !close.empty())
        spec = spec.wrapCode(open, close);

    const size_t saved = out.indentPush(attrNumber(n, Attr::INDENT).value_or(0), false);
    // A heading that does not end in a space gets one, so the first entry does not run into it.
    std::string heading = attrText(n, Attr::HEADING);
    if (!heading.empty() && heading.back() != ' ' && !attrFlag(n, Attr::HEADING_ALONE)) heading.push_back(' ');
    formatter::Legend l(out, heading, spec);
    for (Node e : n)
    {
        if (!visible(e)) continue;
        if (e.type() == Element::Type::BREAK) l.brk();
        else if (e.type() == Element::Type::LEGEND_E) l.entry(attrText(e, Attr::CODE), compose(e));
    }
    l.finish();
    out.indentPop(saved);
}

// The rule under the header: sep picks dash, plus or custom, fill and gap-fill are single characters, joint sits between columns.
static formatter::TableSpec ruled(Node n, formatter::TableSpec spec)
{
    const Attribute* kind = n.attribute(Attr::SEP);
    if (!kind || kind->form != Form::KEYWORD) return spec;

    const auto character = [&n](Attr key, char fallback) {
        const Attribute* a = n.attribute(key);
        return (a && a->form == Form::LITERAL) ? static_cast<char>(a->value) : fallback;
    };
    const Attribute* j = n.attribute(Attr::JOINT);
    const std::string_view joint = (j && j->form == Form::LITERAL) ? n.str(j->value) : std::string_view{};
    const char fill = character(Attr::FILL, '-');

    switch (static_cast<TableSep>(kind->value))
    {
        case TableSep::DASH: return spec.sepDash(fill);
        case TableSep::PLUS: return spec.sepPlus(fill, joint.empty() ? std::string_view("+") : joint);
        case TableSep::CUSTOM: return spec.sepCustom(fill, joint, character(Attr::GAP_FILL, ' '));
    }
    return spec;
}

void Interpreter::table(Node n)
{
    formatter::TableSpec spec;
    if (std::optional<uint32_t> g = attrNumber(n, Attr::GAP)) spec = spec.gap(*g);
    if (std::optional<uint32_t> p = attrNumber(n, Attr::PREFIX)) spec = spec.prefix(*p);
    if (std::optional<uint32_t> g = attrNumber(n, Attr::SUFFIX_GAP)) spec = spec.suffixGap(*g);
    if (attrFlag(n, Attr::NO_HEADER)) spec = spec.noHeader();
    if (attrFlag(n, Attr::HEADER_OVER_PREFIX)) spec = spec.headerOverPrefix();
    if (n.attribute(Attr::HEADER_WHEN_EMPTY)) spec = spec.headerWhenEmpty(attrFlag(n, Attr::HEADER_WHEN_EMPTY));
    if (n.attribute(Attr::FIT)) spec = spec.fit(attrFlag(n, Attr::FIT));
    if (std::string_view key = literal(n, Attr::LABEL); !key.empty()) spec = spec.key(key);
    spec = ruled(n, spec);

    const size_t saved = out.indentPush(attrNumber(n, Attr::INDENT).value_or(0), false);
    formatter::Table t(out, spec);
    {
        const StructureRecorder::Scope shape = structure.table(literal(n, Attr::LABEL));
        columns(n, t);

        for (Node part : n)
        {
            if (!visible(part)) continue;

            if (part.type() == Element::Type::THEAD)
                t.rawHeader(compose(part));
            else if (part.type() == Element::Type::ROW)
                row(part, t);
            else if (part.type() == Element::Type::ROWS)
                each(part, [&] { row(part, t); });
        }
    }

    const size_t rows = t.rowCount();
    t.flush();

    if (rows == 0)
        for (Node part : n)
            if (part.type() == Element::Type::EMPTY)
            {
                const StructureRecorder::Mute silent(structure);
                children(part);
            }
    out.indentPop(saved);
}

void Interpreter::columns(Node n, formatter::Table& t)
{
    for (Node col : n)
    {
        if (col.type() == Element::Type::TGROUP)
        {
            Align align = Align::LEFT;
            if (const Attribute* a = col.attribute(Attr::ALIGN)) align = static_cast<Align>(a->value);
            const size_t id = t.groupBegin(visible(col), attrText(col, Attr::TITLE), engineAlign(static_cast<uint32_t>(align)));
            columns(col, t);
            t.groupEnd(id);
            continue;
        }
        if (col.type() != Element::Type::COL) continue;

        formatter::ColSpec cs;
        if (const Attribute* a = col.attribute(Attr::ALIGN)) cs.cellAlign = engineAlign(a->value);
        if (std::optional<uint32_t> w = attrNumber(col, Attr::W)) cs = cs.w(*w);
        if (std::optional<uint32_t> w = attrNumber(col, Attr::MIN)) cs = cs.min(*w);
        if (std::optional<uint32_t> w = attrNumber(col, Attr::MAX)) cs = cs.max(*w);
        if (std::optional<uint32_t> g = attrNumber(col, Attr::GAP)) cs = cs.gap(*g);
        if (std::optional<uint32_t> c = attrNumber(col, Attr::CONT)) cs = cs.cont(*c);
        if (col.attribute(Attr::HEADER_COUNTS)) cs = cs.headerCounts(attrFlag(col, Attr::HEADER_COUNTS));
        if (const Attribute* h = col.attribute(Attr::H_ALIGN); h && h->form == Form::KEYWORD) cs = headAligned(cs, h->value);
        if (attrFlag(col, Attr::WRAP)) cs = cs.wrap();
        if (attrFlag(col, Attr::TRUNCATE)) cs = cs.truncate();
        if (attrFlag(col, Attr::ELLIPSIS)) cs = cs.ellipsis();
        if (std::string_view key = literal(col, Attr::LABEL); !key.empty()) cs = cs.key(key);

        const std::string title = attrText(col, Attr::TITLE);
        structure.column(literal(col, Attr::LABEL), title, visible(col));
        t.column(visible(col), title, cs);
    }
}

void Interpreter::row(Node n, formatter::Table& t)
{
    const StructureRecorder::Scope shape = structure.row();
    t.rowBegin();
    rowParts(n, t);
    t.rowEnd();
}

void Interpreter::rowParts(Node n, formatter::Table& t)
{
    for (Node part : n)
    {
        switch (part.type())
        {
            case Element::Type::CELL:
            {
                if (visible(part))
                {
                    formatter::Composition c = compose(part);
                    structure.cell(c.text.text());
                    t.cell(std::move(c));
                }
                else
                {
                    structure.omittedCell();
                    t.cellOmit();
                }
                break;
            }
            case Element::Type::PREFIX:
            {
                if (visible(part)) t.prefix(compose(part));
                break;
            }
            case Element::Type::SUFFIX:
            {
                if (visible(part)) t.suffix(compose(part));
                break;
            }
            case Element::Type::DETAIL:
            {
                if (visible(part)) t.detailLine(attrNumber(part, Attr::INDENT).value_or(2), compose(part));
                break;
            }
            default: break;
        }
    }
}

void Interpreter::repeat(Node n)
{
    const size_t saved = out.indentPush(attrNumber(n, Attr::INDENT).value_or(0), false);

    size_t shown = 0;
    {
        const StructureRecorder::Scope shape = structure.array(literal(n, Attr::LABEL));
        shown = each(n, [&] {
            const StructureRecorder::Scope item = structure.item();
            for (Node c : n)
                if (c.type() != Element::Type::SKIP && c.type() != Element::Type::EMPTY) node(c);
        });
    }

    if (shown == 0)
        for (Node c : n)
            if (c.type() == Element::Type::EMPTY)
            {
                const StructureRecorder::Mute silent(structure);
                children(c);
            }

    out.indentPop(saved);
}

void Interpreter::list(Node n)
{
    const size_t saved = out.indentPush(attrNumber(n, Attr::INDENT).value_or(0), false);

    const StructureRecorder::Scope shape = structure.array(literal(n, Attr::LABEL));
    each(n, [&] {
        formatter::Composition c;
        inlineBody(n, c.text);
        structure.element(c.text.text());
        out.line(std::move(c));
    });

    out.indentPop(saved);
}

Value Interpreter::listOf(Node n, uint32_t& scope) const
{
    const Attribute* a = n.attribute(Attr::IN);
    if (!a || a->form != Form::EXPR) return {};

    std::string_view body = n.str(a->value);
    while (!body.empty() && body.front() == ' ') body.remove_prefix(1);
    while (!body.empty() && body.back() == ' ') body.remove_suffix(1);
    const Expression& list = expression(body);
    scope = list.listName().value_or(utils::tokenHash(body));

    Value v = list.evaluate(values);
    if (!v.isList && !v.text.empty())
    {
        Value one = std::move(v);
        v = Value{};
        v.isList = true;
        v.items.push_back(std::move(one));
    }
    return v;
}

bool Interpreter::skipped(Node n) const
{
    for (Node c : n)
        if (c.type() == Element::Type::SKIP && visible(c)) return true;
    return false;
}

formatter::Composition Interpreter::compose(Node n) const
{
    formatter::Composition c;
    inlineInto(n, c.text);
    if (std::optional<uint32_t> h = attrNumber(n, Attr::INDENT); h && n.type() == Element::Type::HANG)
        c.hang = *h;
    return c;
}

namespace
{
// What an element wraps its content in.
struct Brackets
{
    std::string_view open, close;
};

Brackets bracketsOf(Element::Type type)
{
    switch (type)
    {
        case Element::Type::QUOTED: return { "\"", "\"" };
        case Element::Type::PAREN: return { "(", ")" };
        case Element::Type::BRACKET: return { "[", "]" };
        default: return {};
    }
}

// The style an element gives its content: bold for <b>, and its literal colour when it names one.
std::optional<cli::Style> styleOf(Node n)
{
    cli::Style style;
    bool styled = false;
    if (n.type() == Element::Type::B)
    {
        style.modifiers.set(cli::Modifier::BOLD);
        styled = true;
    }
    if (const Attribute* a = n.attribute(Attr::COLOR); a && a->form == Form::KEYWORD)
    {
        style.color = terminalColor(a->value);
        styled = true;
    }
    return styled ? std::optional<cli::Style>(style) : std::nullopt;
}
}

void Interpreter::inlineInto(Node n, formatter::StyledText& text) const
{
    if (n.type() == Element::Type::TEXT)
    {
        interpolateInto(text, n.text());
        return;
    }

    // The line is padded out to a column; nothing is printed of its own.
    if (n.type() == Element::Type::TAB)
    {
        text.padTo(attrNumber(n, Attr::COL).value_or(0));
        return;
    }

    const size_t from = text.text().size();
    const Brackets brackets = bracketsOf(n.type());

    text.append(brackets.open);
    switch (n.type())
    {
        case Element::Type::JOIN: joined(n, text); break;
        case Element::Type::PAD:
        case Element::Type::RJUST:
        case Element::Type::CENTER: fitted(n, text); break;
        case Element::Type::DURATION: durationInto(n, text); break;
        default: inlineBody(n, text); break;
    }

    // The element's own text, without its brackets, is the value of its label.
    if (recordLabels)
    {
        if (const std::string_view label = literal(n, Attr::LABEL); !label.empty())
        {
            std::string_view value = std::string_view(text.text()).substr(from + brackets.open.size());
            while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
            while (!value.empty() && value.back() == ' ') value.remove_suffix(1);
            structure.entry(label, {}, value);
            ++labelsRecorded;
        }
    }
    text.append(brackets.close);

    if (const std::optional<cli::Style> style = styleOf(n)) text.applyStyle(from, *style);
}

// The content once per item, with the separator between.
void Interpreter::joined(Node n, formatter::StyledText& text) const
{
    const std::string sep = attrText(n, Attr::SEP);
    bool first = true;
    each(n, [&] {
        if (!first) text.append(sep);
        first = false;
        inlineBody(n, text);
    });
}

// The content in a field of the given width, never cut.
void Interpreter::fitted(Node n, formatter::StyledText& text) const
{
    formatter::StyledText body;
    inlineBody(n, body);

    const size_t width = attrNumber(n, Attr::WIDTH).value_or(0);
    const size_t fill = body.width() < width ? width - body.width() : 0;

    size_t left = 0;
    if (n.type() == Element::Type::RJUST) left = fill;
    else if (n.type() == Element::Type::CENTER) left = fill / 2;

    text.append(left, ' ');
    text.append(body);
    text.append(fill - left, ' ');
}

void Interpreter::durationInto(Node n, formatter::StyledText& text) const
{
    formatter::StyledText raw;
    inlineBody(n, raw);
    const std::string_view value = raw.text();

    uint64_t seconds = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), seconds);
    const Attribute* style = n.attribute(Attr::STYLE);
    if (error != std::errc() || end != value.data() + value.size() || !style || style->form != Form::KEYWORD)
    {
        text.append(value);
        return;
    }

    static const uint32_t hms = utils::tokenHash("hms"), uptime = utils::tokenHash("uptime"),
                          words = utils::tokenHash("long"), sparse = utils::tokenHash("sparse");
    const std::chrono::seconds length{static_cast<std::chrono::seconds::rep>(seconds)};
    if (style->value == hms) text.append(utils::time::durationClock(length));
    else if (style->value == uptime) text.append(utils::time::durationUptime(length));
    else if (style->value == words) text.append(utils::time::durationWords(length, false));
    else if (style->value == sparse) text.append(utils::time::durationWords(length, true));
    else text.append(value); // `short` has no spelling of its own yet: the seconds stand.
}

void Interpreter::inlineBody(Node n, formatter::StyledText& text) const
{
    if (std::string_view own = n.text(); !own.empty())
    {
        interpolateInto(text, own);
        return;
    }

    for (Node c : n)
        if (c.type() != Element::Type::SKIP && visible(c)) inlineInto(c, text);
}

bool Interpreter::visible(Node n) const
{
    if (const Attribute* a = n.attribute(Attr::IF))
        if (!expression(n.str(a->value)).holds(values)) return false;

    if (const Attribute* a = n.attribute(Attr::UNLESS))
        if (expression(n.str(a->value)).holds(values)) return false;

    if (const std::string_view path = literal(n, Attr::IF_CMD); !path.empty() && !typed(path)) return false;
    if (const std::string_view path = literal(n, Attr::UNLESS_CMD); !path.empty() && typed(path)) return false;

    // With words left to match, only the elements on the way to a matching cmd show.
    if (next >= words.size() || !isSelectable(n.type())) return true;
    if (n.attribute(Attr::CMD)) return matchLength(n) != 0;
    return leadsTo(n);
}

size_t Interpreter::matchLength(Node n) const
{
    const std::string_view path = literal(n, Attr::CMD);
    if (path.empty()) return 0;

    size_t at = next;
    size_t from = 0;
    while (from < path.size())
    {
        size_t to = path.find(' ', from);
        if (to == std::string_view::npos) to = path.size();
        if (at >= words.size() || words[at] != utils::tokenHash(path.substr(from, to - from))) return 0;
        ++at;
        from = to + 1;
    }
    return at - next;
}

// The condition holds for the words no enclosing cmd consumed; settle() skipping modifiers does not hide them.
bool Interpreter::typed(std::string_view condition) const
{
    return conditions.get(condition).holds(words, unconsumed);
}

bool Interpreter::leadsTo(Node n) const
{
    for (Node c : n)
    {
        if (!isSelectable(c.type())) continue;
        if (c.attribute(Attr::CMD) ? matchLength(c) != 0 : leadsTo(c)) return true;
    }
    return false;
}

// A word no cmd below n matches selects nothing here, a modifier for one; it is passed over.
void Interpreter::settle(Node n)
{
    while (next < words.size() && !leadsTo(n)) ++next;
}

const Expression& Interpreter::expression(std::string_view body) const
{
    return expressions.get(body);
}

void Interpreter::interpolateInto(formatter::StyledText& out, std::string_view text) const
{
    if (text.find("${") == std::string_view::npos)
    {
        out.append(text);
        return;
    }

    static thread_local std::string scratch;
    scratch.clear();
    templates.get(text).appendTo(scratch, values);
    out.append(scratch);
}

std::string_view Interpreter::literal(Node n, Attr key) const
{
    const Attribute* a = n.attribute(key);
    return (a && a->form == Form::LITERAL) ? n.str(a->value) : std::string_view{};
}

std::string Interpreter::attrText(Node n, Attr key) const
{
    const Attribute* a = n.attribute(key);
    if (!a) return {};
    if (a->form == Form::EXPR) return expression(n.str(a->value)).evaluate(values).text;
    if (a->form == Form::LITERAL) return std::string(n.str(a->value));
    return {};
}

std::optional<uint32_t> Interpreter::attrNumber(Node n, Attr key) const
{
    const Attribute* a = n.attribute(key);
    if (!a) return std::nullopt;
    if (a->form == Form::LITERAL) return a->value;
    if (a->form != Form::EXPR) return std::nullopt;

    const std::string v = expression(n.str(a->value)).evaluate(values).text;
    uint32_t parsed = 0;
    auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), parsed);
    return ec == std::errc() ? std::optional(parsed) : std::nullopt;
}

bool Interpreter::attrFlag(Node n, Attr key) const
{
    const Attribute* a = n.attribute(key);
    if (!a) return false;
    if (a->form == Form::EXPR) return expression(n.str(a->value)).holds(values);
    if (a->form == Form::KEYWORD) return a->value != "false"_tok;
    return a->value != 0;
}
}
