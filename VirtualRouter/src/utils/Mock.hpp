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
 * @brief Expands to `virtual` when DEBUG or NDEBUG is defined (ENABLE_MOCK), and to nothing when neither is.
 *
 * Applied to methods that test code needs to override via a mock subclass (e.g. swapping a dependency for a fake).
 *
 * @note NDEBUG also enables it, so a release build that defines NDEBUG keeps these methods virtual.
 */
#ifdef ENABLE_MOCK
    #define MOCK virtual
#else
    #define MOCK
#endif

// MOCK HELPER INJECTORS

/**
 * @def INJECT_MOCK(MOCK_IMPL)
 * @brief Expands to @p MOCK_IMPL when ENABLE_MOCK is defined (see @ref MOCK), and to nothing otherwise.
 *
 * Used to splice an entire block of mock-only members (extra methods, test hooks) into a class body.
 */
#ifdef ENABLE_MOCK
    #define INJECT_MOCK(MOCK_IMPL) MOCK_IMPL
#else
    #define INJECT_MOCK(MOCK_IMPL)
#endif

#endif // MOCK_HPP
