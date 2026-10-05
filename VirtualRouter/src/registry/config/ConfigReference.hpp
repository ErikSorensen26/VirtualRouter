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

    void setOwner(utils::Any owner) noexcept
    {
        ownerBack = owner;
    }

    T& get() noexcept
    {
        ensureAllocated();
        return *owned;
    }

    const T& get() const noexcept
    {
        assert(owned);
        return *owned;
    }

    bool hasValue() const noexcept
    {
        return owned != nullptr;
    }

    void reset() noexcept
    {
        delete owned;
        owned = nullptr;
    }

private:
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
