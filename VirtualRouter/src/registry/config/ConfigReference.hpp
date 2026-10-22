/**
 * @file ConfigReference.hpp
 * @brief Fields that own a nested config registry.
 * @ingroup CONFIG
 */

#ifndef CONFIG_REFERENCE_HPP
#define CONFIG_REFERENCE_HPP

#include <cassert>
#include <utility>

#include "registry/config/ConfigTypes.hpp"

namespace config
{
/**
 * @brief Always-present slot-reference field inside a `ConfigRegistry` struct.
 * @ingroup CONFIG
 *
 * A `RegistryContainer` owns a heap-allocated `T`, unconditionally allocated
 * by the constructor so `get()` is always valid. `init()` replaces it with a
 * fresh `T`, discarding whatever was there before.
 *
 * @tparam T  Registry struct type of the referenced scope.
 * @tparam H  Optional applier callback, invoked like other `CallbackHolder` fields.
 * @tparam V  Optional validator callback, invoked like other `CallbackHolder` fields.
 *
 * @see OptionalRegistryContainer
 * @see ConfigRegistry
 */
template <typename T, auto H = nullptr, auto V = nullptr>
class RegistryContainer : public CallbackHolder<RefContainerFieldFlag, T, H, V>
{
public:
    using type = T;

    // CONSTRUCTION

    template <typename S, auto EF>
    RegistryContainer(std::in_place_type_t<S> t, std::in_place_index_t<EF> i)
        : CallbackHolder<RefContainerFieldFlag, T, H, V>(t, i),
          ptr(new T())
    {}
    ~RegistryContainer() { delete ptr; }

    RegistryContainer(const RegistryContainer&) = delete;
    RegistryContainer& operator=(const RegistryContainer&) = delete;

    T& get() noexcept { assert(ptr); return *ptr; }

    const T& get() const noexcept { assert(ptr); return *ptr; }

    /// @brief Replaces the contained registry with a freshly default-constructed one, discarding its prior state.
    void init() {
        delete ptr; // the ctor already allocated; don't orphan it
        ptr = new T();
    }

private:
    T* ptr = nullptr;
};

/**
 * @brief Lazily-allocated, resettable slot-reference field inside a `ConfigRegistry` struct.
 * @ingroup CONFIG
 *
 * An `OptionalRegistryContainer` owns a heap-allocated `T`, allocated by the
 * first non-const `get()` rather than at construction, and freeable again via
 * `reset()`; `hasValue()` reports whether it is currently allocated. The const
 * `get()` never allocates, so check `hasValue()` first.
 *
 * @tparam T  Registry struct type of the referenced scope.
 * @tparam H  Optional applier callback, invoked like other `CallbackHolder` fields.
 * @tparam V  Optional validator callback, invoked like other `CallbackHolder` fields.
 *
 * @see RegistryContainer
 * @see ConfigRegistry
 */
template <typename T, auto H = nullptr, auto V = nullptr>
class OptionalRegistryContainer : public OptionalCallbackHolder<OptionalRefContainerFieldFlag, T, H, V>
{
public:
    using type = T;

    // CONSTRUCTION

    template <typename S, auto EF>
    OptionalRegistryContainer(std::in_place_type_t<S> t, std::in_place_index_t<EF> i)
        : OptionalCallbackHolder<OptionalRefContainerFieldFlag, T, H, V>(t, i)
    {}
    ~OptionalRegistryContainer() { reset(); }

    OptionalRegistryContainer(const OptionalRegistryContainer&) = delete;
    OptionalRegistryContainer& operator=(const OptionalRegistryContainer&) = delete;

    /**
     * @brief Records the owner to wire into the contained `T` once it is allocated.
     *
     * Stored rather than applied immediately because allocation itself is
     * deferred to the first non-const @ref get(); @p owner reaches the
     * contained registry via `setParent()` at that point, from @ref ensureAllocated.
     */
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

    /// @brief Returns the contained registry; asserts it was already allocated by a prior non-const @ref get().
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
    /**
     * @brief Allocates `owned` on first call and applies the owner recorded by @ref setOwner, if any.
     * @warning utils::Any::ptr has no default initializer (see Any.hpp), so `ownerBack.hasValue()` reads
     * uninitialized memory if this runs before @ref setOwner ever does.
     */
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
}

#endif // CONFIG_REFERENCE_HPP
