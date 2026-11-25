/**
 * @file FieldAccessor.hpp
 * @brief Typed accessor wrappers returned by Registry::get().
 * @ingroup CONFIG
 *
 * An accessor is parameterized by the field's value type, not by the field
 * itself. Two hundred `AtomicField<uint8_t>` members share one accessor
 * instantiation; what used to distinguish them (which enum wrote the field,
 * which hook it fires) is passed in as a runtime value.
 *
 * @ref config::wrapField is the single place a field object is turned into the
 * handle callers act through; `Registry::get` and the runtime-index visitor both
 * go through it.
 */

#ifndef FIELD_ACCESSOR_HPP
#define FIELD_ACCESSOR_HPP

#include <algorithm>
#include <cstddef>
#include <mutex>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "utils/RCU.hpp"

#include "registry/config/ConfigRegistry.hpp"

namespace config
{
/**
 * @brief Live accessor for an `AtomicField<T>`, with inheritance traversal and applier firing.
 * @ingroup CONFIG
 *
 * @tparam T The field's value type.
 */
template <typename T>
class AtomicFieldAccessor
{
public:
    using Field = AtomicField<T>;

    AtomicFieldAccessor(Field& f, Context prov, T def, ApplyFn<T> ap, ValidateFn<T> va) noexcept
        : field(f), defValue(def), provider(prov), applier(ap), validator(va)
    {}

    AtomicFieldAccessor(const AtomicFieldAccessor&) = default;
    AtomicFieldAccessor(AtomicFieldAccessor&&) = default;
    AtomicFieldAccessor& operator=(const AtomicFieldAccessor&) = delete; // holds a reference to its field
    AtomicFieldAccessor& operator=(AtomicFieldAccessor&&) = delete;

    /// @brief The effective value: this field's own, or the nearest ancestor's along the mask chain while it inherits.
    inline T load() const noexcept
    {
        const Field* f = &field;
        while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
            f = f->mask;
        return f->value.load(std::memory_order_relaxed);
    }

    /**
     * @brief Stores @p v as an explicit setting made by grammar node @p cmdIdx; the applier fires only if the effective value changed.
     *
     * @param v Value to store.
     * @param cmdIdx Grammar node recorded as the writer.
     * @return False, storing nothing, when the field's validator refuses @p v.
     */
    inline bool set(T v, uint32_t cmdIdx = NO_COMMAND_INDEX) noexcept
    {
        if (validator && !validator(provider, v))
            return false;
        bool apply = load() != v;
        field.value.store(v, std::memory_order_release);
        field.state.store(FieldState::CANNED, std::memory_order_release);
        field.commandIndex = cmdIdx;
        if (apply && applier)
            applier(provider, v);
        return true;
    }

    /// @brief Returns the field to inheriting; the applier fires if that changes the effective value.
    inline void unset() noexcept
    {
        T old = load();
        field.value.store(defValue, std::memory_order_relaxed);
        field.state.store(FieldState::INHERIT, std::memory_order_relaxed);
        T nw = load();
        if (nw != old && applier)
            applier(provider, nw);
    }

    /// @brief Sets the field explicitly to its default value, unlike unset(), which makes it inherit.
    void setDefault() noexcept
    {
        set(getDefault());
    }

    T getDefault() const noexcept
    {
        return defValue;
    }

    /// @brief True when the field holds its own setting instead of inheriting.
    inline bool overridden() const noexcept
    {
        return field.state.load(std::memory_order_relaxed) != FieldState::INHERIT;
    }

    /// @brief The grammar node whose `set()` last wrote this field, or NO_COMMAND_INDEX.
    inline uint32_t commandIndex() const noexcept
    {
        return field.commandIndex;
    }

private:
    Field& field;
    T defValue;
    Context provider;
    ApplyFn<T> applier;
    ValidateFn<T> validator;
};

/**
 * @brief Live accessor for an `OptionalAtomicField<T>`, supporting presence queries and inheritance.
 * @ingroup CONFIG
 *
 * @tparam T The field's value type.
 */
template <typename T>
class OptionalAtomicFieldAccessor
{
public:
    using Field = OptionalAtomicField<T>;

    OptionalAtomicFieldAccessor(Field& f, Context prov, OptApplyFn<T> ap, ValidateFn<T> va) noexcept
        : field(f), provider(prov), applier(ap), validator(va)
    {}

    OptionalAtomicFieldAccessor(const OptionalAtomicFieldAccessor&) = default;
    OptionalAtomicFieldAccessor(OptionalAtomicFieldAccessor&&) = default;

    /// @brief True when a value is present along the mask chain.
    inline bool hasValue() const noexcept
    {
        const Field* f = &field;
        while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
            f = f->mask;
        return f->state.load(std::memory_order_relaxed) == FieldState::CANNED;
    }

    /// @brief The effective value; asserts @ref hasValue() first, since there is no default to fall back on.
    inline T load() const noexcept
    {
        const Field* f = &field;
        while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
            f = f->mask;
        assert(f->state.load(std::memory_order_relaxed) == FieldState::CANNED);
        return f->value.load(std::memory_order_relaxed);
    }

    /**
     * @brief Stores @p v as an explicit setting made by grammar node @p cmdIdx.
     *
     * @param v Value to store.
     * @param cmdIdx Grammar node recorded as the writer.
     * @return False, storing nothing, when the field's validator refuses @p v.
     */
    inline bool set(T v, uint32_t cmdIdx = NO_COMMAND_INDEX) noexcept
    {
        if (validator && !validator(provider, v))
            return false;
        bool apply = !hasValue() || load() != v;
        field.value.store(v, std::memory_order_release);
        field.state.store(FieldState::CANNED, std::memory_order_release);
        field.commandIndex = cmdIdx;
        if (apply && applier)
            applier(provider, &v);
        return true;
    }

    /// @brief Returns the field to inheriting; the applier fires with the mask chain's effective value (or null if none).
    inline void unset() noexcept
    {
        if (field.state.load(std::memory_order_relaxed) != FieldState::INHERIT)
        {
            field.state.store(FieldState::INHERIT, std::memory_order_release);
            const Field* f = &field;
            while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
                f = f->mask;
            bool hasVal = f->state.load(std::memory_order_relaxed) == FieldState::CANNED;
            T v = f->value.load(std::memory_order_relaxed);
            if (applier)
                applier(provider, hasVal ? &v : nullptr);
        }
    }

    /// @brief Sets the field explicitly to absent (UNSET), unlike unset(), which makes it inherit.
    void setDefault() noexcept
    {
        if (field.state.load(std::memory_order_relaxed) != FieldState::UNSET)
        {
            field.state.store(FieldState::UNSET, std::memory_order_release);
            if (applier)
                applier(provider, nullptr);
        }
    }

    /// @brief True when the field holds its own setting (CANNED or UNSET) instead of inheriting.
    inline bool overridden() const noexcept
    {
        return field.state.load(std::memory_order_relaxed) != FieldState::INHERIT;
    }

    /// @brief The grammar node whose `set()` last wrote this field, or NO_COMMAND_INDEX.
    inline uint32_t commandIndex() const noexcept
    {
        return field.commandIndex;
    }

private:
    Field& field;
    Context provider;
    OptApplyFn<T> applier;
    ValidateFn<T> validator;
};

/**
 * @brief Live accessor for a `ValueField<T>`, using RCU-protected heap-allocated storage.
 * @ingroup CONFIG
 *
 * @tparam T The field's value type.
 */
template <typename T>
class ValueFieldAccessor
{
public:
    using Field = ValueField<T>;

    ValueFieldAccessor(Field& f, Context prov, OptApplyFn<T> ap, ValidateFn<T> va) noexcept
        : field(f), provider(prov), applier(ap), validator(va)
    {}

    ValueFieldAccessor(const ValueFieldAccessor&) = default;
    ValueFieldAccessor(ValueFieldAccessor&&) = default;

    /// @brief True when a value is present along the mask chain.
    inline bool hasValue() const noexcept
    {
        const Field* f = &field;
        while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
            f = f->mask;
        return f->state.load(std::memory_order_relaxed) == FieldState::CANNED;
    }

    /// @brief A copy of the effective value, read under an RCU guard; undefined if @ref hasValue() is false.
    inline T load() const noexcept
    {
        const Field* f = &field;
        while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
            f = f->mask;
        utils::RCU::Guard g;
        return *f->value.load(std::memory_order_relaxed);
    }

    /**
     * @brief Heap-allocates a copy of @p v, swaps it in, and retires the old allocation via RCU.
     *
     * @param v Value to copy and store.
     * @param cmdIdx Grammar node recorded as the writer.
     * @return False, storing nothing, when the field's validator refuses @p v.
     */
    inline bool set(T v, uint32_t cmdIdx = NO_COMMAND_INDEX) noexcept
    {
        if (validator && !validator(provider, v))
            return false;
        bool apply = !hasValue() || load() != v;
        T* val = new T(v);
        T* old = field.value.exchange(val, std::memory_order_relaxed);
        utils::RCU::retire([](void* retireCtx) {
            delete static_cast<T*>(retireCtx);
        }, old);
        field.state.store(FieldState::CANNED, std::memory_order_release);
        field.commandIndex = cmdIdx;
        if (apply && applier)
            applier(provider, &v);
        return true;
    }

    /// @brief Returns the field to inheriting; the applier fires with the mask chain's effective value (or null).
    inline void unset() noexcept
    {
        if (field.state.load(std::memory_order_relaxed) != FieldState::INHERIT)
        {
            const bool hadValue = hasValue();
            utils::RCU::Guard oldGuard;
            T* oldPtr = hadValue ? field.value.load(std::memory_order_relaxed) : nullptr;

            field.state.store(FieldState::INHERIT, std::memory_order_relaxed);

            const Field* f = &field;
            while (f->state.load(std::memory_order_relaxed) == FieldState::INHERIT && f->mask)
                f = f->mask;
            bool hasNewValue = f->state.load(std::memory_order_relaxed) == FieldState::CANNED;
            utils::RCU::Guard g;
            T* v = hasNewValue ? f->value.load(std::memory_order_relaxed) : nullptr;

            if (applier && (hadValue != hasNewValue || (hadValue && hasNewValue && *oldPtr != *v)))
                applier(provider, hasNewValue ? v : nullptr);
        }
    }

    /// @brief Sets the field explicitly to absent (UNSET), unlike unset(), which makes it inherit.
    void setDefault() noexcept
    {
        if (field.state.load(std::memory_order_relaxed) != FieldState::UNSET)
        {
            field.state.store(FieldState::UNSET, std::memory_order_release);
            if (applier)
                applier(provider, nullptr);
        }
    }

    /// @brief True when the field holds its own setting instead of inheriting.
    inline bool overridden() const noexcept
    {
        return field.state.load(std::memory_order_relaxed) != FieldState::INHERIT;
    }

    /// @brief The grammar node whose `set()` last wrote this field, or NO_COMMAND_INDEX.
    inline uint32_t commandIndex() const noexcept
    {
        return field.commandIndex;
    }

private:
    Field& field;
    Context provider;
    OptApplyFn<T> applier;
    ValidateFn<T> validator;
};

/**
 * @brief Live accessor for a `ListField<T>`, with mutex-guarded read and write windows.
 * @ingroup CONFIG
 *
 * @tparam T The field's element type.
 */
template <typename T>
class ListFieldAccessor
{
public:
    using Field = ListField<T>;
    using type = std::vector<T>;

    ListFieldAccessor(Field& f, std::mutex& m, Context prov, ListApplyFn<T> ap, ValidateFn<T> va) noexcept
        : field(f), mu(m), provider(prov), applier(ap), validator(va)
    {}

    ListFieldAccessor(const ListFieldAccessor&) = default;
    ListFieldAccessor(ListFieldAccessor&&) = default;

    /// @brief A locked copy of the whole list.
    type get() const noexcept
    {
        type& list = *field.value.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mu);
        return list;
    }

    /// @brief Calls @p fn once per element under the list mutex; a `bool`-returning @p fn stops early by returning true.
    template <typename Fn>
    void readEach(Fn&& fn) const
    {
        type& list = *field.value.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mu);

        for (const auto& element : list)
        {
            if constexpr (std::is_same_v<std::invoke_result_t<Fn&, const T&>, bool>)
            {
                if (fn(element))
                    break;
            }
            else
            {
                fn(element);
            }
        }
    }

    /// @brief The first element, or `std::nullopt` if the list is empty.
    std::optional<T> front() const
    {
        type& list = *field.value.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mu);
        if (!list.empty()) return list.front();
        return std::nullopt;
    }

    /// @brief The last element, or `std::nullopt` if the list is empty.
    std::optional<T> back() const
    {
        type& list = *field.value.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mu);
        if (!list.empty()) return list.back();
        return std::nullopt;
    }

    /// @brief True when some element equals @p value.
    bool contains(T value) const
    {
        type& list = *field.value.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mu);
        return std::any_of(list.begin(), list.end(), [&](const T& v) { return value == v; });
    }

    /// @brief Number of elements.
    size_t size() const
    {
        type& list = *field.value.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mu);
        return list.size();
    }

    /// @brief The grammar node whose add()/set() last wrote this field, or NO_COMMAND_INDEX.
    inline uint32_t commandIndex() const noexcept
    {
        return field.commandIndex;
    }

    /// @brief Replaces the entry equal to @p value, or appends it if none matches.
    void add(T value, uint32_t cmdIdx = NO_COMMAND_INDEX)
    {
        addMatching([&](const T& entry) { return entry == value; }, value, cmdIdx);
    }

    /// @brief Removes the entry equal to @p value, if any.
    void erase(T value)
    {
        eraseMatching([&](const T& entry) { return entry == value; });
    }

    /// @brief Like @ref add, but identifies the entry to replace with `match`.
    template <typename Match>
    void addMatching(Match&& match, T value, uint32_t cmdIdx = NO_COMMAND_INDEX)
    {
        if (validator && !validator(provider, value))
            return;

        field.commandIndex = cmdIdx;
        {
            std::lock_guard<std::mutex> lk(mu);
            type& list = *field.value.load(std::memory_order_relaxed);
            auto it = std::find_if(list.begin(), list.end(), match);
            if (it != list.end())
                *it = value;
            else
                list.push_back(value);
        }
        if (applier)
            applier(provider, value, true);
    }

    /// @brief Like @ref erase, but identifies entries to remove with `match`; fires the applier once per removed entry.
    template <typename Match>
    void eraseMatching(Match&& match, uint32_t cmdIdx = NO_COMMAND_INDEX)
    {
        std::vector<T> removed;
        {
            std::lock_guard<std::mutex> lk(mu);
            type& list = *field.value.load(std::memory_order_relaxed);
            for (auto it = list.begin(); it != list.end();)
            {
                if (match(*it))
                {
                    removed.push_back(std::move(*it));
                    it = list.erase(it);
                }
                else
                    ++it;
            }
        }
        if (!removed.empty())
            field.commandIndex = cmdIdx;
        if (applier)
            for (auto& value : removed)
                applier(provider, value, false);
    }

private:
    Field& field;
    std::mutex& mu;
    Context provider;
    ListApplyFn<T> applier;
    ValidateFn<T> validator;
};

/**
 * @brief Live accessor for an `OwnedListField<T, K>`, backed by an `unordered_map<K, T*>`.
 * @ingroup CONFIG
 *
 * @tparam T Child registry type.
 * @tparam K Key type.
 */
template <typename T, typename K>
class OwnedListFieldAccessor
{
public:
    using Field = OwnedListField<T, K>;
    using type = T;
    using key = K;

    OwnedListFieldAccessor(Field& f, Context prov, OwnedApplyFn<T, K> ap, ValidateFn<K> va) noexcept
        : field(f), parent(prov), provider(prov), applier(ap), validator(va)
    {}

    OwnedListFieldAccessor(const OwnedListFieldAccessor&) = default;
    OwnedListFieldAccessor(OwnedListFieldAccessor&&) = default;

    /// @brief Fires the applier, if one is installed.
    void notifyChanged(T* reg, const key& k) noexcept
    {
        if (applier)
            applier(provider, reg, k);
    }

    /**
     * @brief Inserts a new child entry keyed by `k`, or returns the existing one.
     *
     * @param k  Key identifying the child entry.
     * @param cmdIdx Grammar node recorded as the writer.
     * @return Pointer to the (new or existing) child entry, or `nullptr` if
     *         `k` was rejected by the field's validator.
     */
    type* emplaceBack(const key& k, uint32_t cmdIdx = NO_COMMAND_INDEX) noexcept
    {
        auto [it, ok] = field.children.try_emplace(k, nullptr);
        if (ok)
        {
            if (validator && !validator(provider, const_cast<key&>(it->first)))
            {
                field.children.erase(it);
                return nullptr;
            }
            it->second = new type();
            it->second->setParent(parent);
            it->second->keyCommandIndex = cmdIdx;
            field.commandIndex = cmdIdx;
            notifyChanged(it->second, k);
        }
        return it->second;
    }

    /// @brief Finds a child entry by key.
    inline typename std::unordered_map<key, type*>::const_iterator find(const key& k) const noexcept
    {
        return field.children.find(k);
    }

    /// @brief Returns the past-the-end iterator for the local children map.
    inline typename std::unordered_map<key, type*>::const_iterator end() const noexcept
    {
        return field.children.end();
    }

    /// @brief Returns the begin iterator for the local children map.
    inline typename std::unordered_map<key, type*>::const_iterator begin() const noexcept
    {
        return field.children.begin();
    }

    /// @brief Returns the pointer-map of local children.
    inline std::unordered_map<key, type*>& get() noexcept { return field.children; }

    /// @brief Returns the pointer-map of local children, const-qualified.
    inline const std::unordered_map<key, type*>& get() const noexcept { return field.children; }

    /// @brief Checks whether a child entry with key `k` exists.
    inline bool contains(const key& k) const noexcept { return field.children.contains(k); }

    /// @brief Removes the child entry identified by `k` and fires the applier.
    inline void erase(const key& k) noexcept
    {
        auto it = field.children.find(k);
        if (it != field.children.end())
        {
            notifyChanged(nullptr, k);
            delete it->second;
            field.children.erase(it);
        }
    }

    /// @brief Removes all child entries and fires the applier.
    inline void clear() noexcept
    {
        for (auto& [k, v] : field.children)
        {
            notifyChanged(nullptr, k);
            delete v;
        }
        field.children.clear();
    }

private:
    Field& field;
    Context parent;
    Context provider;
    OwnedApplyFn<T, K> applier;
    ValidateFn<K> validator;
};

/**
 * @brief Wraps field @p I of @p self in the accessor its kind requires.
 *
 * This is the one place that maps a field object to the handle callers act
 * through, so `Registry::get`, the runtime-index visitor and anything else that
 * reaches a field go through the same mapping instead of repeating it.
 *
 * Appliers and validators are bound here rather than at the hook: the field's
 * index is known, so `runApplier`/`runValidator` are selected at compile time and
 * the hook itself stays a plain static function of the registry.
 *
 * @tparam Base Registry struct type deriving from @ref Registry.
 * @tparam I    Zero-based field index, in the struct's declaration order.
 * @param self Registry instance the field belongs to.
 * @return Reference-container fields are returned as themselves (their parent
 *         wired up); every other kind is returned as its accessor.
 */
template <typename Base, std::size_t I>
decltype(auto) wrapField(Base& self) noexcept
{
    using Field = refl::FieldTypeAt<Base, I>;

    decltype(auto) field = refl::fieldOf<Base, I>(self);
    Context provider(&self);

    if constexpr (IsRefContainer<Field>)
    {
        field.get().setParent(&self);
        return field;
    }
    else if constexpr (IsOptionalRefContainer<Field>)
    {
        field.setOwner(&self);
        return field;
    }
    else if constexpr (IsAtomicField<Field>)
    {
        using T = typename Field::type;
        ApplyFn<T> ap = nullptr;
        ValidateFn<T> va = nullptr;
        if constexpr (refl::isCallback<Base, I>())
            ap = +[](Context& s, T& v) { utils::Any::cast<Base*>(s)->template runApplier<I>(false, v); };
        if constexpr (refl::isValidator<Base, I>())
            va = +[](Context& s, T& v) { return utils::Any::cast<Base*>(s)->template runValidator<I>(v); };
        return AtomicFieldAccessor<T>(field, provider, field.defaultValue(), ap, va);
    }
    else if constexpr (IsOptionalAtomicField<Field>)
    {
        using T = typename Field::type;
        OptApplyFn<T> ap = nullptr;
        ValidateFn<T> va = nullptr;
        if constexpr (refl::isCallback<Base, I>())
            ap = +[](Context& s, T* v) { utils::Any::cast<Base*>(s)->template runApplier<I>(false, v); };
        if constexpr (refl::isValidator<Base, I>())
            va = +[](Context& s, T& v) { return utils::Any::cast<Base*>(s)->template runValidator<I>(v); };
        return OptionalAtomicFieldAccessor<T>(field, provider, ap, va);
    }
    else if constexpr (IsValueField<Field>)
    {
        using T = typename Field::type;
        OptApplyFn<T> ap = nullptr;
        ValidateFn<T> va = nullptr;
        if constexpr (refl::isCallback<Base, I>())
            ap = +[](Context& s, T* v) { utils::Any::cast<Base*>(s)->template runApplier<I>(false, v); };
        if constexpr (refl::isValidator<Base, I>())
            va = +[](Context& s, T& v) { return utils::Any::cast<Base*>(s)->template runValidator<I>(v); };
        return ValueFieldAccessor<T>(field, provider, ap, va);
    }
    else if constexpr (IsListField<Field>)
    {
        using T = typename Field::element;
        ListApplyFn<T> ap = nullptr;
        ValidateFn<T> va = nullptr;
        if constexpr (refl::isCallback<Base, I>())
            ap = +[](Context& s, T& v, bool add) { utils::Any::cast<Base*>(s)->template runApplier<I>(false, v, add); };
        if constexpr (refl::isValidator<Base, I>())
            va = +[](Context& s, T& v) { return utils::Any::cast<Base*>(s)->template runValidator<I>(v); };
        return ListFieldAccessor<T>(field, self.mu, provider, ap, va);
    }
    else
    {
        using T = typename Field::type;
        using K = typename Field::key;
        OwnedApplyFn<T, K> ap = nullptr;
        ValidateFn<K> va = nullptr;
        if constexpr (refl::isCallback<Base, I>())
            ap = +[](Context& s, T* v, const K& k) { utils::Any::cast<Base*>(s)->template runApplier<I>(false, v, k); };
        if constexpr (refl::isValidator<Base, I>())
            va = +[](Context& s, K& v) { return utils::Any::cast<Base*>(s)->template runValidator<I>(v); };
        return OwnedListFieldAccessor<T, K>(field, provider, ap, va);
    }
}

/**
 * @brief Builds the accessor or child reference for the field named by @p M.
 *
 * @tparam M Pointer to one of @p Base's config field members.
 * @return The accessor, or the child reference.
 */
template <typename Base>
template <auto M>
decltype(auto) Registry<Base>::get() noexcept
{
    return wrapField<Base, refl::fieldIndexV<Base, M>>(*static_cast<Base*>(this));
}

/// @brief Builds the accessor or child reference for the field at index @p I.
template <typename Base>
template <std::size_t I>
decltype(auto) Registry<Base>::getAt() noexcept
{
    return wrapField<Base, I>(*static_cast<Base*>(this));
}

template <typename Base>
template <auto M>
decltype(auto) Registry<Base>::get() const noexcept
{
    return const_cast<Registry&>(*this).template get<M>();
}
}

#endif // FIELD_ACCESSOR_HPP
