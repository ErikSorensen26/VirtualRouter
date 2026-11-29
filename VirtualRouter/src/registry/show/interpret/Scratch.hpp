/**
 * @file Scratch.hpp
 * @brief Reusable texts for nested rendering, so a render does not allocate a text per element.
 * @ingroup SHOW
 */

#ifndef SHOW_SCRATCH_HPP
#define SHOW_SCRATCH_HPP

#include <cstddef>
#include <memory>
#include <vector>

#include "registry/show/format/Text.hpp"

namespace show
{
/// @brief One reusable text per nesting level in use.
class ScratchPool
{
public:
    /// @brief An empty text borrowed for a scope; leases are returned in the reverse order they were taken.
    class Lease
    {
    public:
        explicit Lease(ScratchPool& pool) : pool(pool)
        {
            if (pool.depth == pool.texts.size()) pool.texts.push_back(std::make_unique<formatter::StyledText>());
            text = pool.texts[pool.depth++].get();
            text->clear();
        }
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease() { --pool.depth; }
        formatter::StyledText& get() const { return *text; }

    private:
        ScratchPool& pool;
        formatter::StyledText* text;
    };

private:
    std::vector<std::unique_ptr<formatter::StyledText>> texts;
    size_t depth = 0;
};
}

#endif // SHOW_SCRATCH_HPP
