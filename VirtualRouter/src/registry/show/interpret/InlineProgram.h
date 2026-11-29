/**
 * @file InlineProgram.h
 * @brief Compiles an element's inline content into a flat run of ops, so a row repeats no walk over the format.
 * @ingroup SHOW
 */

#ifndef SHOW_INLINE_PROGRAM_H
#define SHOW_INLINE_PROGRAM_H

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "registry/show/interpret/Plan.h"

namespace show
{
/// @brief One step of a compiled inline element: text to append, a name to read, a condition to jump on, or a child to hand back to the walker.
struct InlineOp
{
    enum class Code : uint8_t
    {
        LITERAL,          ///< Appends @c text.
        READ,             ///< Appends the text of the one name @c expr reads, in place.
        EVAL,             ///< Appends the text @c expr evaluates to.
        JUMP_IF_NOT,      ///< Goes to @c target unless @c expr holds.
        JUMP_IF,          ///< Goes to @c target when @c expr holds.
        CHILD,            ///< Renders @c plan whatever its visibility says, which was decided before.
        CHILD_IF_VISIBLE, ///< Renders @c plan when visible() says so.
        MARK,             ///< Remembers where the element's text begins.
        STYLE,            ///< Gives everything since the last MARK @c style.
        DURATION          ///< Appends the seconds the one name @c expr reads, spelled in the style whose token hash is @c target.
    };

    Code code = Code::LITERAL;
    uint32_t target = 0;
    std::string_view text;
    const Expression* expr = nullptr;
    const ElementPlan* plan = nullptr;
    cli::Style style;
};

/// @brief A compiled element.
struct InlineProgram
{
    /// @brief The most styles open at once, so a runner can keep their marks in an array.
    static constexpr size_t MAX_MARKS = 8;

    std::vector<InlineOp> ops;
    bool plain = false; ///< The program only writes text (no style, no child), so it can run into any string.
};

/// @brief Appends the whole seconds @p value spells in the duration style @p style; any other value or style is appended as it is.
void appendDuration(std::string& out, std::string_view value, uint32_t style);

/**
 * @brief Compiles the programs of one render and owns them.
 * @ingroup SHOW
 *
 * A program ignores the typed words, so it is only valid while no typed word is left to match.
 */
class InlineCompiler
{
public:
    explicit InlineCompiler(PlanStore& plans) : plans(plans) {}

    /// @brief @p p compiled with its brackets and style, or null when it cannot be.
    const InlineProgram* programFor(const ElementPlan& p)
    {
        if (!p.program) p.program = compile(p);
        return *p.program;
    }

    /// @brief @p p's content alone: its own text or, failing that, its children.
    const InlineProgram& bodyProgramFor(const ElementPlan& p)
    {
        if (!p.bodyProgram) p.bodyProgram = &compileBodyOnly(p);
        return *p.bodyProgram;
    }

private:
    const InlineProgram* compile(const ElementPlan& p);
    const InlineProgram& compileBodyOnly(const ElementPlan& p);

    /// @brief True when @p p's inline content can be compiled: it carries nothing the walker has to see itself.
    bool compilable(const ElementPlan& p);

    /// @brief Appends the ops that render @p p with its brackets and style; false (nothing added) when it cannot.
    bool compileInto(const ElementPlan& p, std::vector<InlineOp>& ops, size_t depth);

    /// @brief Appends the ops for @p p's own text or, failing that, its children.
    void compileBody(const ElementPlan& p, std::vector<InlineOp>& ops, size_t depth);

    /// @brief Appends the ops for child @p c, with its conditions.
    void compileChild(const ElementPlan& c, std::vector<InlineOp>& ops, size_t depth);

    PlanStore& plans;
    std::vector<std::unique_ptr<InlineProgram>> programs;
};
}

#endif // SHOW_INLINE_PROGRAM_H
