/**
 * @file Callback.hpp
 * @brief A function pointer and the context it is called with, for callbacks that have to be stored.
 * @ingroup UTILS
 */

#ifndef UTILS_CALLBACK_HPP
#define UTILS_CALLBACK_HPP

#include <memory>
#include <utility>

namespace utils
{
template <typename Signature>
struct Callback;

/**
 * @brief A function pointer and the context pointer it is handed.
 * @ingroup UTILS
 *
 * It does not own its context: nothing is copied, stored or freed, so the context must stay alive for as long as the
 * callback can be called. Copying one copies the two pointers.
 *
 * A signature may be `noexcept`, and then so must the function be.
 *
 * @tparam R       What the callback returns.
 * @tparam Args    What the caller passes, after the context.
 * @tparam NoThrow Whether the signature is `noexcept`.
 */
template <typename R, typename... Args, bool NoThrow>
struct Callback<R(Args...) noexcept(NoThrow)>
{
    using Function = R (*)(void* context, Args...) noexcept(NoThrow); ///< The function, which takes the context first.

    Function fn = nullptr;   ///< Null when the callback is empty.
    void* context = nullptr; ///< Passed to @c fn unchanged.

    constexpr Callback() noexcept = default;

    /**
     * @brief Pairs a function with its context; a captureless lambda converts to the function.
     *
     * @param function Called with @p contextPointer ahead of the caller's arguments.
     * @param contextPointer What @p function is handed.
     */
    constexpr Callback(Function function, void* contextPointer) noexcept : fn(function), context(contextPointer) {}

    /**
     * @brief A callback that calls a member function of @p object.
     *
     * @tparam Method The member function, e.g. `&Lease::onExpire`.
     * @param object  The object to call it on; it must outlive the callback.
     * @return The bound callback.
     */
    template <auto Method, typename T>
    static constexpr Callback bind(T& object) noexcept
    {
        return Callback(
            [](void* target, Args... args) noexcept(NoThrow) -> R
            {
                return (static_cast<T*>(target)->*Method)(std::forward<Args>(args)...);
            },
            std::addressof(object));
    }

    /**
     * @brief Calls the function with the context and @p args. The callback must not be empty.
     *
     * @param args Forwarded to the function.
     * @return What the function returns.
     */
    R operator()(Args... args) const noexcept(NoThrow) { return fn(context, std::forward<Args>(args)...); }

    /// @brief True when a function is set.
    explicit constexpr operator bool() const noexcept { return fn != nullptr; }
};
} // namespace utils

#endif // UTILS_CALLBACK_HPP
