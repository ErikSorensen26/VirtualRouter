/**
 * @file ShowSource.hpp
 * @brief The interface a stat hands the show executor its context through.
 * @ingroup SHOW
 */

#ifndef SHOW_SOURCE_HPP
#define SHOW_SOURCE_HPP

namespace show
{
class ShowContext;

/// @brief A stat a registry's context can bind; each one defines showContext() in its show .cpp.
struct ShowSource
{
    /// @brief The show context over this stat.
    virtual ShowContext showContext() = 0;

protected:
    ~ShowSource() = default;
};
}

#endif // SHOW_SOURCE_HPP
