/**
 * @file Plan.h
 * @brief Everything the interpreter needs to know about the elements of a format, resolved once per render.
 * @ingroup SHOW
 */

#ifndef SHOW_PLAN_H
#define SHOW_PLAN_H

#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "cli/terminal/Style.hpp"
#include "command/show/nodes/CmdCondition.h"
#include "command/show/nodes/ElementSchema.hpp"
#include "command/show/nodes/FormatNode.hpp"
#include "registry/show/interpret/Expression.h"

namespace show
{
struct InlineProgram;

/**
 * @brief Remembers the parsed form of each text a render reads, so a loop over rows parses each text once.
 * @ingroup SHOW
 *
 * Entries are keyed by the text's address and length, not its contents: the texts live in the compiled format, which
 * outlives the render, so the same text is always the same bytes. It must never be given a temporary string.
 *
 * @tparam T Parsed type, constructible from the text.
 */
template <typename T>
class TextCache
{
public:
    /**
     * @brief The parsed form of @p text, built on first use.
     *
     * @param text Text in storage that outlives the cache.
     * @return A reference that stays valid for the life of the cache.
     */
    const T& get(std::string_view text)
    {
        const auto key = std::make_pair(text.data(), text.size());
        auto it = entries.find(key);
        if (it == entries.end()) it = entries.emplace(key, T(text)).first;
        return it->second;
    }

private:
    std::map<std::pair<const char*, size_t>, T> entries;
};

/// @brief A number an element carries: nothing, a literal, or an expression evaluated each time it is read.
struct ElementNumber
{
    enum class Kind : uint8_t { NONE, LITERAL, EXPR };
    Kind kind = Kind::NONE;
    uint32_t literal = 0;
    const Expression* expr = nullptr;
};

/// @brief A text an element carries: nothing, a literal, or an expression evaluated each time it is read.
struct ElementText
{
    const Expression* expr = nullptr;
    std::string_view literal;
};

/**
 * @brief What the interpreter knows about one element.
 *
 * A row of a 5000-row table visits the same few elements 5000 times; looking up an element's attributes (a binary
 * search each), parsing its expressions and finding their cached parse (a map lookup) per visit is most of what a
 * render costs. The plan does each once, the first time the element is visited, and a visit then reads plain fields.
 * Children are planned in one run the first time their parent is expanded, so a sibling that is never visited is
 * never resolved. The fields are filled lazily by the PlanStore that owns the plan.
 */
struct ElementPlan
{
    // Set when the plan is made.
    Node node;                                    ///< The element this plan describes.
    Element::Type type = Element::Type::TEXT;     ///< Its type, copied out of the record.
    bool selectable = false;                      ///< The type can carry a `cmd`.
    bool hasCmd = false;                          ///< The element carries a `cmd` attribute of any form.

    // Which of the groups below have been filled.
    mutable bool ready = false;                   ///< PlanStore::ensure().
    mutable bool cmdReady = false;                ///< PlanStore::ensureCmd().
    mutable bool inReady = false;                 ///< PlanStore::ensureIn().
    mutable bool kidsReady = false;               ///< PlanStore::kidsOf().

    // Filled by ensure().
    mutable bool unconditional = false;           ///< No `if`, `unless`, `if-cmd` or `unless-cmd`: only typed words can hide it.
    mutable const Expression* ifExpr = nullptr;
    mutable const Expression* unlessExpr = nullptr;
    mutable std::string_view ifCmd, unlessCmd;
    mutable const cmdcond::Condition* ifCmdCond = nullptr;     ///< Parsed on first use.
    mutable const cmdcond::Condition* unlessCmdCond = nullptr;
    mutable std::string_view ownText;             ///< The element's own text, empty when it has none.
    mutable const TextTemplate* tmpl = nullptr;   ///< Its parse, set only when it holds `${...}`.
    mutable std::string_view open, close;         ///< The brackets the element wraps its content in.
    mutable std::optional<cli::Style> style;      ///< The literal style it gives its content.
    mutable std::string_view label;               ///< The literal `label`.
    mutable ElementNumber indent, width, col;
    mutable ElementText sep;

    // Filled by ensureCmd() and ensureIn().
    mutable std::span<const uint32_t> cmdWords;   ///< Hash of each word of the `cmd` path.
    mutable const Expression* inExpr = nullptr;   ///< The `in` expression of a list element.
    mutable std::optional<uint32_t> inVar;        ///< Its name, when the whole expression is one plain name.
    mutable uint32_t scope = 0;                   ///< The key each item is entered under.

    // Filled with the children.
    mutable std::span<const ElementPlan> kids;
    mutable bool hasSkip = false;                 ///< A child is a SKIP element.

    // Filled by the InlineCompiler.
    mutable std::optional<const InlineProgram*> program;  ///< The element compiled with its brackets and style; null when it cannot be.
    mutable const InlineProgram* bodyProgram = nullptr;   ///< Its content alone.
};

/// @brief @p n's @p key attribute's literal text; empty when @p n has no such attribute or it is not a literal.
inline std::string_view literalOf(Node n, Attr key)
{
    const Attribute* a = n.attribute(key);
    return (a && a->form == Form::LITERAL) ? n.str(a->value) : std::string_view{};
}

/**
 * @brief Owns one render's plans and the parsed texts they point to.
 * @ingroup SHOW
 */
class PlanStore
{
public:
    /// @brief A new plan for @p n.
    const ElementPlan& planOf(Node n);

    /// @brief The plans of @p p's children, made on first use.
    std::span<const ElementPlan> kidsOf(const ElementPlan& p)
    {
        if (!p.kidsReady) buildKids(p);
        return p.kids;
    }

    /// @brief Whether a child of @p p is a SKIP element.
    bool hasSkip(const ElementPlan& p)
    {
        if (!p.kidsReady) buildKids(p);
        return p.hasSkip;
    }

    /// @brief Fills the fields every visit reads.
    void ensure(const ElementPlan& p)
    {
        if (!p.ready) resolve(p);
    }

    /// @brief Hashes the `cmd` path.
    void ensureCmd(const ElementPlan& p)
    {
        if (!p.cmdReady) resolveCmd(p);
    }

    /// @brief Resolves the `in` attribute.
    void ensureIn(const ElementPlan& p)
    {
        if (!p.inReady) resolveIn(p);
    }

    /// @brief The parsed form of a `${...}` expression body.
    const Expression& expression(std::string_view body) { return expressions.get(body); }

    /// @brief The parsed form of an `if-cmd` or `unless-cmd` text.
    const cmdcond::Condition& condition(std::string_view text) { return conditions.get(text); }

    ElementNumber numberOf(Node n, Attr key);
    ElementText textOf(Node n, Attr key);

private:
    void buildKids(const ElementPlan& p);
    void resolve(const ElementPlan& p);
    void resolveCmd(const ElementPlan& p);
    void resolveIn(const ElementPlan& p);

    TextCache<Expression> expressions;          ///< Each ${...} body, parsed once per render.
    TextCache<cmdcond::Condition> conditions;   ///< Each if-cmd / unless-cmd text, parsed once per render.
    TextCache<TextTemplate> templates;          ///< Each text with ${...} in it, split once per render.
    std::vector<std::unique_ptr<ElementPlan[]>> runs;     ///< Every planned run of children; the plans point into it.
    std::vector<std::unique_ptr<uint32_t[]>> cmdHashes;   ///< Every hashed `cmd` path.
};
}

#endif // SHOW_PLAN_H
