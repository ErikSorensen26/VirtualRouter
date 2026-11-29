#pragma once
//
// futex_util.hpp
//
// A deliberately thin wrapper around the raw Linux futex(2) syscall,
// operating directly on a std::atomic<uint32_t> that lives inside a
// shared-memory mapping.
//
// Why not std::atomic<T>::wait()/notify() (C++20)? Those are allowed to be
// implemented however a given standard library likes, and are not
// guaranteed by the standard to work across *process* boundaries, only
// across threads. On Linux, futex() keys off the physical page backing
// the address (via the kernel's internal futex hash, not the virtual
// address), which is exactly what makes it safe to use across processes
// that each map the same shared-memory object at different virtual
// addresses — but that cross-process guarantee is a Linux kernel property
// of futex() itself, not something std::atomic::wait is specified to
// preserve. Calling the syscall directly keeps that guarantee explicit and
// keeps full control over FUTEX_WAIT vs FUTEX_WAIT_PRIVATE (we always want
// the non-PRIVATE, cross-process variants here).
//
#include <atomic>
#include <cerrno>
#include <cstdint>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

namespace shm {

// Blocks the calling thread until `word` no longer equals `expected`, or
// until it is woken by futex_wake(), or (if timeout_ms >= 0) until
// timeout_ms milliseconds elapse. Returns false on timeout, true
// otherwise (including the case where `word` had already changed before
// the call — this mirrors FUTEX_WAIT's own "recheck and return
// immediately" behavior, so callers should always recheck their actual
// condition in a loop rather than trusting the return value alone).
inline bool futex_wait(std::atomic<std::uint32_t>& word, std::uint32_t expected,
                        int timeout_ms = -1) noexcept {
    struct timespec ts{};
    struct timespec* ts_ptr = nullptr;
    if (timeout_ms >= 0) {
        ts.tv_sec = timeout_ms / 1000;
        ts.tv_nsec = (static_cast<long>(timeout_ms) % 1000) * 1000000L;
        ts_ptr = &ts;
    }
    long rc = ::syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word),
                         FUTEX_WAIT, expected, ts_ptr, nullptr, 0);
    if (rc == 0) return true;
    if (errno == EAGAIN) return true;    // word != expected already: treat as "woken"
    if (errno == ETIMEDOUT) return false;
    if (errno == EINTR) return true;     // let the caller's loop recheck
    return true;
}

// Wakes up to `max_waiters` threads/processes blocked in futex_wait() on
// `word`. Use UINT32_MAX-equivalent (INT_MAX) to wake everyone.
inline void futex_wake(std::atomic<std::uint32_t>& word,
                        int max_waiters = 1) noexcept {
    ::syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word), FUTEX_WAKE,
              max_waiters, nullptr, nullptr, 0);
}

}  // namespace shm
