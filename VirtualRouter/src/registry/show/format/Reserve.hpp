/**
 * @file Reserve.hpp
 * @brief Growing the show engine's big buffers cheaply.
 * @ingroup SHOW
 */

#ifndef SHOW_RESERVE_HPP
#define SHOW_RESERVE_HPP

#include <sys/mman.h>
#include <cstddef>
#include <cstdint>

namespace show::formatter
{
/// @brief Makes room for @p capacity elements, and asks for huge pages on the part of the block a 2 MB page fits in: one huge page replaces 512 first-touch faults.
template <typename V>
void reserveHuge(V& v, size_t capacity)
{
    if (capacity <= v.capacity()) return;
    v.reserve(capacity);
#ifdef MADV_HUGEPAGE
    constexpr uintptr_t HUGE = uintptr_t{2} << 20;
    const uintptr_t at = reinterpret_cast<uintptr_t>(v.data());
    const uintptr_t first = (at + HUGE - 1) & ~(HUGE - 1);
    const uintptr_t last = (at + v.capacity() * sizeof(typename V::value_type)) & ~(HUGE - 1);
    if (last > first) ::madvise(reinterpret_cast<void*>(first), last - first, MADV_HUGEPAGE);
#endif
}
}

#endif // SHOW_RESERVE_HPP
