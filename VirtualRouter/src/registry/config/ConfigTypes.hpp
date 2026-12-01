/**
 * @file ConfigTypes.hpp
 * @brief Core field types, flag traits, and C++ concepts used by the registry.
 * @ingroup CONFIG
 */

/**
 * @defgroup CONFIG Configuration Registry
 * @brief Type-safe, hierarchical configuration storage for all protocol and system scopes.
 */

#ifndef CONFIG_TYPES_HPP
#define CONFIG_TYPES_HPP

#include <atomic>
#include <cassert>
#include <concepts>
#include <cstdint>
#include <optional> // IWYU pragma: keep
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>
#include "utils/Any.hpp"

namespace config
{
// TYPE ALIASES

/// @brief Type-erased handle to whatever object a registry's appliers/validators should call back into.
using Context = utils::Any;

template <typename T>
using ApplyFn = void (*)(Context&, T&); ///< Callback signature for live-notification appliers.
template <typename T>
using OptApplyFn = void (*)(Context&, T*); ///< Callback signature for optional-field appliers; nullptr when the value is cleared.
template <typename T>
using ListApplyFn = void (*)(Context&, T&, bool); ///< Callback signature for list appliers; the bool is true on add, false on remove.
template <typename T, typename K>
using OwnedApplyFn = void (*)(Context&, T*, const K&); ///< Callback signature for owned-list appliers.
template <typename T>
using ValidateFn = bool (*)(Context& ctx, T& val); ///< Callback signature for validators.

/// @brief Context type lambda @p Fn takes first; declared only, used inside decltype.
template <typename C, typename R, typename F, typename... Args>
C& ctxOf(R (F::*)(C&, Args...) const);

/**
 * @brief Thunk running the first lambda of @p Fns whose context type is the one bound; none match is a no-op.
 * Generic and captureless, so the callback slot's own signature picks the parameters after the context.
 */
template <typename R, auto... Fns>
constexpr auto spread()
{
    return [](Context& ctx, auto... args) -> R
    {
        std::conditional_t<std::is_void_v<R>, char, R> out{};
        (void)([&] {
            using C = std::remove_reference_t<decltype(ctxOf(&std::decay_t<decltype(Fns)>::operator()))>;
            if (auto* c = Context::cast<C*>(ctx))
            {
                if constexpr (std::is_void_v<R>) Fns(*c, args...);
                else out = Fns(*c, args...);
                return true;
            }
            return false;
        }() || ...);
        if constexpr (!std::is_void_v<R>) return out;
    };
}

/// @brief A registry's `ContextTypes`: every type its context may be bound to.
template <typename... Ctx>
struct Contexts
{
    using Ctxs = std::tuple<Ctx...>;
};

/// @brief Callback thunk from one or more captureless lambdas, each taking a different context type first.
template <auto... Fns>
constexpr auto withCb()
{
    return spread<void, Fns...>();
}

/// @brief Validator thunk from one or more captureless lambdas; false when none matches the bound context.
template <auto... Fns>
constexpr auto withVb()
{
    return spread<bool, Fns...>();
}

/// @brief Command-tree node index of a field never written from the CLI.
inline constexpr uint32_t NO_COMMAND_INDEX = 0xFFFFFFFFu;

// FIELD FLAG TAGS

/// @brief Base flag type that marks a type as a registry config field.
struct AtomicFieldFlag {};
struct OptionalAtomicFieldFlag : AtomicFieldFlag {}; ///< @brief Atomic field that may be absent.
struct RefContainerFieldFlag {};                     ///< @brief Always-present child registry.
struct OptionalRefContainerFieldFlag {};             ///< @brief Lazily-allocated child registry.
struct ListFieldFlag {};                             ///< @brief Mutex-guarded list field.
struct ValueFieldFlag {};                            ///< @brief RCU-guarded optional value field.
struct OwnedListFieldFlag {};                        ///< @brief Keyed map of child registry entries.
struct IgnoreCompareFlag {};                         ///< @brief Tuple member excluded from entry comparison.

// FIELD CONCEPTS

/// @brief Satisfied by any registry field type that exposes a nested `::type` alias.
template <typename T>
concept IsFieldBase =
    requires { typename T::type; };

/// @brief Satisfied by field types that support masking (expose `setMask(const T*)`).
template <typename T>
concept IsMaskable =
    requires(T& f, const T* p) { f.setMask(p); };

/// @brief Satisfied by required (non-optional) atomic config fields.
template <typename T>
concept IsAtomicField =
    IsFieldBase<T> &&
    std::derived_from<T, AtomicFieldFlag> &&
    (!std::derived_from<T, OptionalAtomicFieldFlag>);

/// @brief Satisfied by optional atomic config fields (`hasValue()` may return false).
template <typename T>
concept IsOptionalAtomicField =
    IsFieldBase<T> &&
    std::derived_from<T, OptionalAtomicFieldFlag>;

/// @brief Satisfied by reference-container fields that hold a child scope handle.
template <typename T>
concept IsRefContainer =
    IsFieldBase<T> &&
    std::derived_from<T, RefContainerFieldFlag>;

/// @brief Satisfied by optional reference-container fields that hold a child scope handle.
template <typename T>
concept IsOptionalRefContainer =
    IsFieldBase<T> &&
    std::derived_from<T, OptionalRefContainerFieldFlag>;

/// @brief Satisfied by mutex-guarded list config fields.
template <typename T>
concept IsListField =
    IsFieldBase<T> &&
    std::derived_from<T, ListFieldFlag>;

/// @brief Satisfied by mutex-guarded, optional value config fields.
template <typename T>
concept IsValueField =
    IsFieldBase<T> &&
    std::derived_from<T, ValueFieldFlag>;

/// @brief Satisfied by owned-list fields that hold a keyed map of child scopes.
template <typename T>
concept IsOwnedListField =
    IsFieldBase<T> &&
    std::derived_from<T, OwnedListFieldFlag>;

/// @brief Satisfied by tuple members wrapped in @ref IgnoreCompare.
template <typename T>
concept IsIgnoreCompare =
    std::derived_from<T, IgnoreCompareFlag>;

/// @brief True for a bare bool tuple member, or the same seen through IgnoreCompare<bool>.
template <typename T>
concept IgnoredBool =
    IsIgnoreCompare<T> && std::is_same_v<typename T::type, bool>;

/**
 * @brief Indicates whether a field uses its own value or inherits from its parent.
 * @ingroup CONFIG
 */
enum class FieldState : uint8_t
{
    INHERIT, ///< Field defers to its parent scope; no local override.
    CANNED,  ///< Field has a locally-set value that shadows the parent.
    UNSET,   ///< Field is not currently set, but does not support inheritance.
};

/**
 * @brief Lock-free config field backed by `std::atomic<T>`.
 * @ingroup CONFIG
 *
 * Stores a value that can be read concurrently from any thread without a lock.
 * When a parent scope is set (via `setMask()`), `load()` transparently falls
 * through to the parent if the local value is in `INHERIT` state.
 *
 * The declared default is
 * carried in the object: `AtomicField<uint16_t> HELLO{5};` is the whole
 * declaration, and `unset()` restores @ref def.
 *
 * @tparam T Value type. Must be trivially copyable and fit in `std::atomic<T>`.
 */
template <typename T>
class AtomicField : public AtomicFieldFlag
{
public:
    using type = T;
    static constexpr bool isConfigField = true;

    constexpr AtomicField(T defaultValue = T{}) noexcept
        : value(defaultValue), def(defaultValue)
    {}

    void setMask(const AtomicField* p) noexcept { mask = p; }
    void clearMask() noexcept { mask = nullptr; }

    T defaultValue() const noexcept { return def; }
    FieldState getState() const noexcept { return state.load(std::memory_order_relaxed); }

private:
    template <typename> friend class AtomicFieldAccessor;

    std::atomic<T> value{};                             ///< Stored value; authoritative when state == CANNED.
    T def{};                                            ///< The declared default, restored by unset().
    std::atomic<FieldState> state{FieldState::INHERIT}; ///< Whether a local override is active.
    uint32_t commandIndex = NO_COMMAND_INDEX;           ///< Node that last wrote the field.
    const AtomicField* mask = nullptr;
};

/**
 * @brief Lock-free config field that may be absent (no default value).
 * @ingroup CONFIG
 *
 * @tparam T Value type. Must be trivially copyable and fit in `std::atomic<T>`.
 */
template <typename T>
class OptionalAtomicField : public OptionalAtomicFieldFlag
{
public:
    using type = T;
    static constexpr bool isConfigField = true;

    constexpr OptionalAtomicField() noexcept = default;

    void setMask(const OptionalAtomicField* p) noexcept { mask = p; }
    void clearMask() noexcept { mask = nullptr; }

    FieldState getState() const noexcept { return state.load(std::memory_order_relaxed); }

private:
    template <typename> friend class OptionalAtomicFieldAccessor;

    std::atomic<T> value{};                             ///< Stored value; authoritative when state == CANNED.
    std::atomic<FieldState> state{FieldState::INHERIT}; ///< Whether a local value has been set.
    uint32_t commandIndex = NO_COMMAND_INDEX;           ///< Node that last wrote the field.
    const OptionalAtomicField* mask = nullptr;
};

/**
 * @brief RCU-protected config field for non-atomic value types that may be absent.
 * @ingroup CONFIG
 *
 * @tparam T Value type (non-trivially copyable or too large for `std::atomic`).
 */
template <typename T>
class ValueField : public ValueFieldFlag
{
public:
    using type = T;
    static constexpr bool isConfigField = true;

    constexpr ValueField() noexcept = default;
    ~ValueField() { delete value.load(std::memory_order_relaxed); }

    void setMask(const ValueField* p) noexcept { mask = p; }
    void clearMask() noexcept { mask = nullptr; }

    FieldState getState() const noexcept { return state.load(std::memory_order_relaxed); }

private:
    template <typename> friend class ValueFieldAccessor;

    std::atomic<type*> value = nullptr;                 ///< Guarded value; authoritative when state == CANNED.
    std::atomic<FieldState> state{FieldState::INHERIT}; ///< Whether a local value has been set.
    uint32_t commandIndex = NO_COMMAND_INDEX;           ///< Node that last wrote the field.
    const ValueField* mask = nullptr;
};

/**
 * @brief Mutex-protected config field for non-atomic value types.
 * @ingroup CONFIG
 *
 * @tparam T Element type (heap-allocated or non-atomic-capable).
 */
template <typename T>
class ListField : public ListFieldFlag
{
public:
    using element = T;
    using type    = std::vector<element>;
    static constexpr bool isConfigField = true;

    ListField() : value(new type()) {}
    ~ListField() { delete value.load(std::memory_order_relaxed); }

private:
    template <typename> friend class ListFieldAccessor;

    std::atomic<type*> value = nullptr; ///< Guarded value.
    uint32_t commandIndex = NO_COMMAND_INDEX;
};

/**
 * @brief Registry field that owns a keyed map of child config scopes.
 * @ingroup CONFIG
 *
 * @tparam T Registry struct type of the child entries.
 * @tparam K Key type used to index children (must be hashable).
 */
template <typename T, typename K>
class OwnedListField : public OwnedListFieldFlag
{
public:
    using type = T; ///< Child entry type.
    using key = K;  ///< Key type used to look up children.
    static constexpr bool isConfigField = true;

    OwnedListField() = default;
    ~OwnedListField()
    {
        for (auto& [k, v] : children)
            delete v;
    }
    OwnedListField(const OwnedListField&) = delete;
    OwnedListField& operator=(const OwnedListField&) = delete;

private:
    template <typename, typename> friend class OwnedListFieldAccessor;

    std::unordered_map<key, type*> children{}; ///< Pointer-owning child entries.
    uint32_t commandIndex = NO_COMMAND_INDEX;  ///< Node that last wrote the field.
};

/**
 * @brief The hook signatures a field kind declares, derived from its value type.
 *
 * A hook's signature is not written down at the hook; it is whatever this maps
 * the field to, which is also what a marked field's slot type holds.
 *
 * @tparam Field One of the field classes above.
 */
template <typename Field>
struct HookSig;

template <typename T>
struct HookSig<AtomicField<T>>
{
    using Apply = ApplyFn<T>;
    using Validate = ValidateFn<T>;
};

template <typename T>
struct HookSig<OptionalAtomicField<T>>
{
    using Apply = OptApplyFn<T>;
    using Validate = ValidateFn<T>;
};

template <typename T>
struct HookSig<ValueField<T>>
{
    using Apply = OptApplyFn<T>;
    using Validate = ValidateFn<T>;
};

template <typename T>
struct HookSig<ListField<T>>
{
    using Apply = ListApplyFn<T>;
    using Validate = ValidateFn<T>;
};

template <typename T, typename K>
struct HookSig<OwnedListField<T, K>>
{
    using Apply = OwnedApplyFn<T, K>;
    using Validate = ValidateFn<K>;
};

/**
 * @brief Wrapper that makes a value participate in config field storage but be
 *        excluded from equality comparisons between list entries.
 *
 * @tparam T Underlying value type to store.
 */
template <typename T>
struct IgnoreCompare : public IgnoreCompareFlag
{
    using type = T;
    T value;

    IgnoreCompare() = default;
    IgnoreCompare(const T& v) : value(v) {}
    IgnoreCompare(T&& v) : value(std::move(v)) {}

    operator T&() { return value; }
    operator const T&() const { return value; }

    IgnoreCompare& operator=(const T& v) { value = v; return *this; }
    IgnoreCompare& operator=(T&& v) { value = std::move(v); return *this; }

    friend bool operator==(const IgnoreCompare&, const IgnoreCompare&) { return true; }
    friend bool operator!=(const IgnoreCompare&, const IgnoreCompare&) { return false; }
};
}

#endif // CONFIG_TYPES_HPP
