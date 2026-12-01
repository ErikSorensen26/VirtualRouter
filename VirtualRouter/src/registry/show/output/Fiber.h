/**
 * @file Fiber.h
 * @brief A function run on a stack of its own, which can stop part-way and be resumed.
 * @ingroup SHOW
 */

#ifndef SHOW_FIBER_H
#define SHOW_FIBER_H

#include "utils/Callback.hpp"
#include <ucontext.h>

#include <cstddef>
#include <exception>
#include <utility>

namespace show
{
/**
 * @brief Runs a body on its own stack, in the thread that resumes it: no thread is started.
 * @ingroup SHOW
 *
 * resume() runs the body until it calls yield() or returns. A fiber destroyed part-way does not unwind its body, so an
 * owner that cares must first resume it until finished().
 */
class Fiber
{
public:
    using Body = utils::Callback<void()>; ///< What a fiber runs.

    /// @brief A fiber over @p body; nothing runs, and no stack is made, until the first resume().
    explicit Fiber(Body body) : body(body) {}
    ~Fiber();

    Fiber(const Fiber&) = delete;
    Fiber& operator=(const Fiber&) = delete;

    /**
     * @brief From outside: runs the body until it yields or returns.
     * @throws std::runtime_error when there is no memory for the stack.
     */
    void resume();

    /// @brief From inside the body: goes back to whoever resumed it.
    void yield() { switchOut(false); }

    /// @brief Whether the body has been resumed at least once.
    bool started() const noexcept { return begun; }

    /// @brief Whether the body has returned or thrown.
    bool finished() const noexcept { return done; }

    /// @brief What the body threw, handed over once; null when it has thrown nothing.
    std::exception_ptr takeError() noexcept { return std::exchange(error, nullptr); }

private:
    static void entry();
    void start();
    void run();
    void switchIn();
    void switchOut(bool last);

    Body body;
    bool begun = false, done = false;
    std::exception_ptr error;
    void* stack = nullptr;
    ucontext_t caller{}, own{};

    // Where AddressSanitizer is told each switch goes; unused without it.
    void* callerFake = nullptr;
    void* ownFake = nullptr;
    const void* callerBottom = nullptr;
    size_t callerSize = 0;

    static thread_local Fiber* starting;
};
}

#endif // SHOW_FIBER_H
