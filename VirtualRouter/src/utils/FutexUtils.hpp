/**
 * @file FutexUtils.hpp
 * @brief Thin wrappers over the Linux futex syscall for cross-process wait/wake on a 32-bit atomic word.
 * @ingroup UTILS
 */

#ifndef FUTEX_UTILS_HPP
#define FUTEX_UTILS_HPP

#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

namespace utils
{
/**
 * @brief Sleeps until @p word is woken, but only if it still holds @p expected.
 *
 * Uses the shared (non-PRIVATE) futex ops, so the word may live in a shm mapping touched by several processes.
 *
 * @param word      Futex word to wait on.
 * @param expected  Value @p word must still hold for the sleep to start; if it already changed the call returns at once.
 * @param timeoutMs Relative timeout in milliseconds; negative waits forever.
 * @return False only if the timeout elapsed; true for a wake, a value mismatch, a signal or any other error, so callers must re-check their condition.
 */
inline bool futexWait(std::atomic<uint32_t>& word, uint32_t expected, int timeoutMs = -1) noexcept
{
    struct timespec ts{};
    struct timespec* tsPtr = nullptr;
    if (timeoutMs >= 0)
    {
        ts.tv_sec = timeoutMs / 1000;
        ts.tv_nsec = (static_cast<long>(timeoutMs) % 1000) * 1000000L;
        tsPtr = &ts;
    }
    long rc = ::syscall(SYS_futex, reinterpret_cast<uint32_t*>(&word), FUTEX_WAIT, expected, tsPtr, nullptr, 0);

    if (rc == 0) return true;
    if (errno == EAGAIN) return true;
    if (errno == ETIMEDOUT) return false;
    if (errno == EINTR) return true;
    return true;
}

/**
 * @brief Wakes up to @p count threads sleeping in futexWait() on @p word.
 * @param word  Futex word to wake waiters on.
 * @param count Maximum number of waiters to wake; defaults to all of them.
 * @return Number of waiters actually woken, or 0 if the syscall failed.
 */
inline void futexWake(std::atomic<uint32_t>& word, int count = INT_MAX) noexcept
{
    ::syscall(SYS_futex, reinterpret_cast<uint32_t*>(&word), FUTEX_WAKE, count, nullptr, nullptr, 0);
}
}

#endif // FUTEX_UTILS_HPP
