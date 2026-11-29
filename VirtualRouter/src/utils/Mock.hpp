/**
 * @file Mock.hpp
 * @brief Mock/test utilities for unit testing.
 * @ingroup UTILS
 */

#ifndef MOCK_HPP
#define MOCK_HPP

// Enforce consistent build across all translation units
#if defined(DEBUG) && defined(NDEBUG)
#error "DEBUG and NDEBUG both defined — invalid configuration"
#endif

#if defined(DEBUG) || defined(NDEBUG)
    #define ENABLE_MOCK
#endif

/**
 * @def MOCK
 * @brief Expands to `virtual` in debug/test builds (ENABLE_MOCK), or to nothing in release builds.
 *
 * Applied to methods that test code needs to override via a mock subclass
 * (e.g. swapping a dependency for a fake). Because this changes whether the
 * method is virtual, it affects vtable layout and binary size/ABI between
 * debug and release builds — the method must still be called polymorphically
 * correctly in both configurations, just without the vtable indirection in
 * release.
 */
#ifdef ENABLE_MOCK
    #define MOCK virtual
#else
    #define MOCK
#endif

// MOCK HELPER INJECTORS

/**
 * @def INJECT_MOCK(MOCK_IMPL)
 * @brief Expands to @p MOCK_IMPL in debug/test builds, or to nothing in release builds.
 *
 * Used to splice an entire block of mock-only members (extra methods, test
 * hooks) into a class body, keeping the release build free of any trace of
 * them rather than just making individual methods virtual (see @ref MOCK).
 */
#ifdef ENABLE_MOCK
    #define INJECT_MOCK(MOCK_IMPL) MOCK_IMPL
#else
    #define INJECT_MOCK(MOCK_IMPL)
#endif

// TCP

/**
 * @def MOCK_TCP_ENGINE_SWAP_H
 * @brief Declares `Tcp::swapEngineForTesting(TcpEngine*)`, injected into `Tcp` via @ref INJECT_MOCK.
 *
 * Lets tests replace the real TcpEngine with a mock/fake after construction,
 * without exposing the swap in release builds.
 */
#define MOCK_TCP_ENGINE_SWAP_H \
    public: \
    void swapEngineForTesting(TcpEngine* newEngine);

/**
 * @def MOCK_TCP_ENGINE_SWAP_CPP
 * @brief Defines `Tcp::swapEngineForTesting`: deletes the current engine and installs @p newEngine.
 *
 * Pairs with @ref MOCK_TCP_ENGINE_SWAP_H; expanded once in Tcp.cpp.
 */
#define MOCK_TCP_ENGINE_SWAP_CPP \
    void Tcp::swapEngineForTesting(TcpEngine* newEngine) \
    { \
        delete engine; \
        engine = newEngine; \
    }

// PROCESS QUEUE

/**
 * @def MOCK_PROCESS_QUEUE_MUTEX
 * @brief Adds a public `std::recursive_mutex mu` member, injected via @ref INJECT_MOCK.
 *
 * Exposed only in mock builds so test code can lock the same mutex the queue
 * uses internally, e.g. to deterministically block processing while asserting
 * on intermediate state.
 */
#define MOCK_PROCESS_QUEUE_MUTEX \
    public: std::recursive_mutex mu;

/**
 * @def MOCK_PROCESS_QUEUE_MUTEX_GETTER
 * @brief Adds a public `getLock()` accessor returning the owning object's `sub.mu`, injected via @ref INJECT_MOCK.
 *
 * Lets test code reach a nested sub-object's @ref MOCK_PROCESS_QUEUE_MUTEX
 * mutex through its owner, for the same deterministic-blocking use case.
 */
#define MOCK_PROCESS_QUEUE_MUTEX_GETTER \
    public: std::recursive_mutex& getLock() { return id->sub.mu; }

/**
 * @def MOCK_PROCESS_QUEUE_LOCK
 * @brief Locks the @ref MOCK_PROCESS_QUEUE_MUTEX `mu` member for the current scope.
 */
#define MOCK_PROCESS_QUEUE_LOCK \
    std::lock_guard<std::recursive_mutex> lock(mu);

#endif // MOCK_HPP
