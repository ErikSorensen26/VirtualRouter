/**
 * @file RegistryContext.hpp
 * @brief The context a registry binds: the owner its hooks call, and the stat its shows read.
 * @ingroup CONFIG
 */

#ifndef CONFIG_REGISTRY_CONTEXT_HPP
#define CONFIG_REGISTRY_CONTEXT_HPP

#include "registry/show/data/OwnerStat.hpp"
#include "registry/show/data/ShowSource.hpp"
#include "utils/Any.hpp"

namespace config
{
/**
 * @brief A utils::Any over the bound owner that also keeps the owner's stat, found while the owner's type is known.
 *
 * Hooks take it as a utils::Any. set() and reset() must be called through this type, or the saved stat goes stale.
 */
class RegistryContext : public utils::Any
{
public:
    /**
     * @brief Binds @p owner, saving its stat when it publishes one.
     *
     * @tparam T The owner's type, complete here.
     * @param owner The object to bind.
     */
    template <typename T>
    void set(T* owner) noexcept
    {
        // HasStat is false for an incomplete type, which would silently save no stat.
        static_assert(requires { sizeof(T); }, "a context owner must be complete where it is bound");
        utils::Any::set(owner);
        source = nullptr;
        if constexpr (::show::HasStat<T>)
        {
            if (owner) source = &::show::statOf(*owner);
        }
    }

    /// @brief Unbinds the owner and its stat.
    void reset() noexcept
    {
        utils::Any::reset();
        source = nullptr;
    }

    /// @brief The bound owner's stat; null when nothing is bound or the owner publishes none.
    ::show::ShowSource* showSource() const noexcept { return source; }

private:
    ::show::ShowSource* source = nullptr;
};
}

#endif // CONFIG_REGISTRY_CONTEXT_HPP
