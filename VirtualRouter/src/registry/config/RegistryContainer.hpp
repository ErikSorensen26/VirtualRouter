/**
 * @file RegistryContainer.hpp
 * @brief Fields that own a nested config registry.
 * @ingroup CONFIG
 */

#ifndef CONFIG_REFERENCE_HPP
#define CONFIG_REFERENCE_HPP

#include <cassert>

#include "registry/config/ConfigTypes.hpp"

namespace config
{
/**
 * @brief Always-present slot-reference field inside a registry struct.
 * @ingroup CONFIG
 *
 * @tparam T Registry struct type of the referenced scope.
 */
template <typename T>
class RegistryContainer : public RefContainerFieldFlag
{
public:
    using type = T;
    static constexpr bool isConfigField = true;

    RegistryContainer() : ptr(new T()) {}
    ~RegistryContainer() { delete ptr; }

    RegistryContainer(const RegistryContainer&) = delete;
    RegistryContainer& operator=(const RegistryContainer&) = delete;

    T& get() noexcept { assert(ptr); return *ptr; }

    const T& get() const noexcept { assert(ptr); return *ptr; }

    /// @brief Replaces the contained registry with a freshly default-constructed one.
    void init()
    {
        delete ptr;
        ptr = new T();
    }

private:
    T* ptr = nullptr;
};

/**
 * @brief Lazily-allocated, resettable slot-reference field inside a registry struct.
 * @ingroup CONFIG
 *
 * @tparam T Registry struct type of the referenced scope.
 */
template <typename T>
class OptionalRegistryContainer : public OptionalRefContainerFieldFlag
{
public:
    using type = T;
    static constexpr bool isConfigField = true;

    OptionalRegistryContainer() = default;
    ~OptionalRegistryContainer() { reset(); }

    OptionalRegistryContainer(const OptionalRegistryContainer&) = delete;
    OptionalRegistryContainer& operator=(const OptionalRegistryContainer&) = delete;

    /// @brief Records the owner to wire into the contained `T` once it is allocated.
    void setOwner(utils::Any owner) noexcept
    {
        ownerBack = owner;
    }

    /// @brief Allocates the contained registry on first use, then returns it.
    T& get() noexcept
    {
        ensureAllocated();
        return *owned;
    }

    /// @brief Returns the contained registry; asserts it was already allocated.
    const T& get() const noexcept
    {
        assert(owned);
        return *owned;
    }

    /// @brief True once the first non-const @ref get() has allocated the contained registry.
    bool hasValue() const noexcept
    {
        return owned != nullptr;
    }

    /// @brief Frees the contained registry, if allocated; the next @ref get() allocates a fresh one.
    void reset() noexcept
    {
        delete owned;
        owned = nullptr;
    }

private:
    /// @brief Allocates `owned` on first call and applies the owner recorded by @ref setOwner, if any.
    void ensureAllocated()
    {
        if (!owned)
        {
            owned = new T();
            if (ownerBack.hasValue())
                owned->setParent(ownerBack);
        }
    }

    T* owned = nullptr;
    utils::Any ownerBack;
};

/// @brief A slot-reference field's applier gets the contained registry by reference; its validator vets that reference.
template <typename T>
struct HookSig<RegistryContainer<T>>
{
    using Apply = ApplyFn<T>;
    using Validate = ValidateFn<T>;
};

/// @brief A lazily-allocated slot-reference field's applier gets a pointer, nullptr when the slot is cleared.
template <typename T>
struct HookSig<OptionalRegistryContainer<T>>
{
    using Apply = OptApplyFn<T>;
    using Validate = ValidateFn<T>;
};
}

#endif // CONFIG_REFERENCE_HPP
