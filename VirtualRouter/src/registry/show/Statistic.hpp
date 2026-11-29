/**
 * @file Statistic.hpp
 * @brief The marker a protocol puts on the member that holds the stat its show reads.
 * @ingroup SHOW
 */

#ifndef SHOW_STATISTIC_HPP
#define SHOW_STATISTIC_HPP

namespace show
{
/**
 * @brief Member marker: this public member of a protocol class is the stat its show reads.
 *
 * Written `[[= show::Statistic{}]]` beside the member, which holds the stat by value. Kept apart from
 * ShowBuilder.hpp so an owner can carry the marker without pulling in the reflection that reads it.
 */
struct Statistic
{
};
}

#endif // SHOW_STATISTIC_HPP
