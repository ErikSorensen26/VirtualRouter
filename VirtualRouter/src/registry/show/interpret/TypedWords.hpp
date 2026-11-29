/**
 * @file TypedWords.hpp
 * @brief The words typed after a show command's own, and how far a render has matched them.
 * @ingroup SHOW
 */

#ifndef SHOW_TYPED_WORDS_HPP
#define SHOW_TYPED_WORDS_HPP

#include <cstddef>
#include <cstdint>
#include <span>

#include "command/show/nodes/CmdCondition.h"

namespace show
{
/**
 * @brief The typed words as token hashes with two cursors into them.
 *
 * Descending into a `cmd` element consumes the words it matched for its own children. A copy taken before descending and
 * assigned back afterwards hands the same words to its siblings, which are matched against them again.
 */
struct TypedWords
{
    std::span<const uint32_t> words; ///< Hashes of the command words typed after the show action's own.
    size_t next = 0;                 ///< The first word no cmd has consumed yet.
    size_t unconsumed = 0;           ///< The first word the enclosing cmds left, whether or not skip() has passed over it.

    /// @brief Whether a word is left for some cmd to match.
    bool pending() const noexcept { return next < words.size(); }

    /// @brief How many words @p path matches: all of it, word for word from the next one, or 0.
    size_t match(std::span<const uint32_t> path) const noexcept
    {
        size_t at = next;
        for (const uint32_t hash : path)
        {
            if (at >= words.size() || words[at] != hash) return 0;
            ++at;
        }
        return at - next;
    }

    /// @brief Consumes @p count words that a cmd matched.
    void consume(size_t count) noexcept
    {
        next += count;
        unconsumed = next;
    }

    /// @brief Passes over a word that selects nothing here; if-cmd and unless-cmd still see it.
    void skip() noexcept { ++next; }

    /// @brief Evaluates a parsed `if-cmd`/`unless-cmd` body against the words left unconsumed by any enclosing cmd.
    bool satisfies(const cmdcond::Condition& condition) const { return condition.holds(words, unconsumed); }
};
}

#endif // SHOW_TYPED_WORDS_HPP
