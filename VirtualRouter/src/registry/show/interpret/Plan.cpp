// Plan.cpp

#include "registry/show/interpret/Plan.h"

#include <algorithm>

#include "registry/show/format/Text.hpp"
#include "utils/TokenHash.hpp"

namespace show
{
namespace
{
cli::Color terminalColor(uint32_t hash)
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

// The fields every visit reads, which are cheap enough to fill as soon as a plan is made.
void identify(ElementPlan& plan, Node node)
{
    plan.node = node;
    plan.type = node.type();
    plan.selectable = isSelectable(plan.type);
    plan.hasCmd = node.attribute(Attr::CMD) != nullptr;
}
}

const ElementPlan& PlanStore::planOf(Node n)
{
    auto run = std::make_unique<ElementPlan[]>(1);
    identify(run[0], n);
    runs.push_back(std::move(run));
    return runs.back()[0];
}

void PlanStore::buildKids(const ElementPlan& p)
{
    p.kidsReady = true;
    const size_t count = p.node.size();
    if (!count) return;

    auto run = std::make_unique<ElementPlan[]>(count);
    size_t at = 0;
    for (Node c : p.node)
    {
        identify(run[at], c);
        p.hasSkip = p.hasSkip || run[at].type == Element::Type::SKIP;
        ++at;
    }
    p.kids = std::span<const ElementPlan>(run.get(), count);
    runs.push_back(std::move(run));
}

ElementNumber PlanStore::numberOf(Node n, Attr key)
{
    ElementNumber number;
    const Attribute* a = n.attribute(key);
    if (!a) return number;
    if (a->form == Form::LITERAL)
    {
        number.kind = ElementNumber::Kind::LITERAL;
        number.literal = a->value;
    }
    else if (a->form == Form::EXPR)
    {
        number.kind = ElementNumber::Kind::EXPR;
        number.expr = &expression(n.str(a->value));
    }
    return number;
}

ElementText PlanStore::textOf(Node n, Attr key)
{
    ElementText text;
    const Attribute* a = n.attribute(key);
    if (!a) return text;
    if (a->form == Form::EXPR) text.expr = &expression(n.str(a->value));
    else if (a->form == Form::LITERAL) text.literal = n.str(a->value);
    return text;
}

void PlanStore::resolve(const ElementPlan& p)
{
    p.ready = true;
    const Node n = p.node;

    if (const Attribute* a = n.attribute(Attr::IF)) p.ifExpr = &expression(n.str(a->value));
    if (const Attribute* a = n.attribute(Attr::UNLESS)) p.unlessExpr = &expression(n.str(a->value));
    p.ifCmd = literalOf(n, Attr::IF_CMD);
    p.unlessCmd = literalOf(n, Attr::UNLESS_CMD);
    p.unconditional = !p.ifExpr && !p.unlessExpr && p.ifCmd.empty() && p.unlessCmd.empty();

    p.ownText = n.text();
    if (p.ownText.find("${") != std::string_view::npos) p.tmpl = &templates.get(p.ownText);

    const Brackets brackets = bracketsOf(p.type);
    p.open = brackets.open;
    p.close = brackets.close;
    p.style = styleOf(n);
    p.label = literalOf(n, Attr::LABEL);
    p.indent = numberOf(n, Attr::INDENT);

    switch (p.type)
    {
        case Element::Type::JOIN: p.sep = textOf(n, Attr::SEP); break;
        case Element::Type::PAD:
        case Element::Type::RJUST:
        case Element::Type::CENTER: p.width = numberOf(n, Attr::WIDTH); break;
        case Element::Type::TAB: p.col = numberOf(n, Attr::COL); break;
        default: break;
    }
}

void PlanStore::resolveCmd(const ElementPlan& p)
{
    p.cmdReady = true;
    const std::string_view path = literalOf(p.node, Attr::CMD);
    if (path.empty()) return;

    const size_t words = 1 + static_cast<size_t>(std::ranges::count(path, ' '));
    auto hashes = std::make_unique<uint32_t[]>(words);
    size_t count = 0;
    size_t from = 0;
    while (from < path.size())
    {
        size_t to = path.find(' ', from);
        if (to == std::string_view::npos) to = path.size();
        hashes[count++] = utils::tokenHash(path.substr(from, to - from));
        from = to + 1;
    }
    p.cmdWords = std::span<const uint32_t>(hashes.get(), count);
    cmdHashes.push_back(std::move(hashes));
}

void PlanStore::resolveIn(const ElementPlan& p)
{
    p.inReady = true;
    const Attribute* a = p.node.attribute(Attr::IN);
    if (!a || a->form != Form::EXPR) return;

    const std::string_view body = formatter::trimSpaces(p.node.str(a->value));
    p.inExpr = &expression(body);
    p.scope = p.inExpr->listName().value_or(utils::tokenHash(body));
    p.inVar = p.inExpr->variable();
}
}
