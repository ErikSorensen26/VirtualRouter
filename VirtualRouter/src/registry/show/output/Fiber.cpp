// Fiber.cpp

#include "registry/show/output/Fiber.h"

#include <sys/mman.h>
#include <unistd.h>

#include <stdexcept>

#if defined(__SANITIZE_ADDRESS__)
extern "C"
{
void __sanitizer_start_switch_fiber(void** fakeStackSave, const void* bottom, size_t size);
void __sanitizer_finish_switch_fiber(void* fakeStackSave, const void** bottomOld, size_t* sizeOld);
}
#endif

namespace show
{
namespace
{
// Address space for a fiber's stack; only the part it uses is ever given memory.
constexpr size_t STACK_BYTES = size_t{2} << 20;
}

thread_local Fiber* Fiber::starting = nullptr;

Fiber::~Fiber()
{
    if (stack) munmap(stack, STACK_BYTES);
}

void Fiber::resume()
{
    if (!begun) start();
    switchIn();
}

void Fiber::start()
{
    stack = mmap(nullptr, STACK_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK | MAP_NORESERVE, -1, 0);
    if (stack == MAP_FAILED)
    {
        stack = nullptr;
        throw std::runtime_error("no stack for the render");
    }
    mprotect(stack, static_cast<size_t>(sysconf(_SC_PAGESIZE)), PROT_NONE);   // a guard page at the far end
    getcontext(&own);
    own.uc_stack.ss_sp = stack;
    own.uc_stack.ss_size = STACK_BYTES;
    own.uc_link = nullptr;
    makecontext(&own, &Fiber::entry, 0);
    starting = this;
    begun = true;
}

void Fiber::entry()
{
    starting->run();
}

void Fiber::run()
{
#if defined(__SANITIZE_ADDRESS__)
    __sanitizer_finish_switch_fiber(nullptr, &callerBottom, &callerSize);
#endif
    try
    {
        body();
    }
    catch (...)
    {
        error = std::current_exception();
    }
    done = true;
    switchOut(true);
}

void Fiber::switchIn()
{
#if defined(__SANITIZE_ADDRESS__)
    __sanitizer_start_switch_fiber(&callerFake, stack, STACK_BYTES);
#endif
    swapcontext(&caller, &own);
#if defined(__SANITIZE_ADDRESS__)
    __sanitizer_finish_switch_fiber(callerFake, nullptr, nullptr);
#endif
}

void Fiber::switchOut([[maybe_unused]] bool last)
{
#if defined(__SANITIZE_ADDRESS__)
    __sanitizer_start_switch_fiber(last ? nullptr : &ownFake, callerBottom, callerSize);
#endif
    swapcontext(&own, &caller);
#if defined(__SANITIZE_ADDRESS__)
    if (!last) __sanitizer_finish_switch_fiber(ownFake, &callerBottom, &callerSize);
#endif
}
}
