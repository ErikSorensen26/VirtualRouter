/**
 * @file CrashHandler.hpp
 * @brief Signal handlers that write timestamped crash reports to disk on fatal signals.
 * @ingroup UTILS
 */

#ifndef CRASH_HANDLER_HPP
#define CRASH_HANDLER_HPP

namespace utils
{
/**
 * @brief Installs the crash handler for all commonly fatal signals.
 *
 * Covers SIGSEGV, SIGABRT, SIGBUS, SIGFPE and SIGILL. The handler writes the signal name, PID and a stack trace to a
 * timestamped file under /var/VirtualRouter/log, compresses it with gzip and calls _exit(1), so it never returns. The
 * gzip system() call is not async-signal-safe; it runs after the report has been written. Call once at process startup,
 * before spawning any threads, so that every thread inherits the handlers.
 */
void setupCrashLogging();
} // namespace utils

#endif // CRASH_HANDLER_HPP
