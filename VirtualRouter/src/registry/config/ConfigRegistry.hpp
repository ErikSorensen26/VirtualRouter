/**
 * @file ConfigRegistry.hpp
 * @brief Hierarchical configuration registry: field storage, inheritance, and masking.
 * @ingroup CONFIG
 */

#ifndef CONFIG_REGISTRY_HPP
#define CONFIG_REGISTRY_HPP

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>
#include <Any.hpp>

#include "registry/config/ConfigTypes.hpp"
#include "registry/config/ConfigTraits.hpp"
#include "registry/config/Reflection.hpp"

namespace config
{
/// @brief The registry struct a config field's member pointer belongs to.
template <typename M>
struct FieldOwner;

template <typename Base, typename Field>
struct FieldOwner<Field Base::*>
{
    using type = Base;
};

/**
 * @brief True when @p M names a config field of registry @p Base.
 *
 * Two registries' field lists are unrelated types, so a member pointer says on
 * its own which registry it belongs to -- which is what tells an overload
 * taking one registry's fields apart from one taking another's.
 */
template <auto M, typename Base>
concept IsFieldOf = std::is_same_v<typename FieldOwner<decltype(M)>::type, Base>;

/**
 * @class Registry
 * @brief Hierarchical configuration registry with field masking and inheritance.
 *
 * `Base` is the deriving struct; its config field members, in declaration
 * order, are this registry's fields, and `Base` is the registry's identity.
 *
 *     struct EigrpRegistry : config::Registry<EigrpRegistry>
 *     {
 *         [[= config::CB{}]] config::AtomicField<uint8_t> VARIANCE{1};
 *     };
 *
 * The marker is what gives `VARIANCE` its entry in the registry .cpp's `cb`
 * object (see @ref defineHooks); nothing is named after anything.
 *
 * A registry needs no constructor, destructor or friend declaration of its own:
 * the base default-constructs, the owner link is set through @ref setParent, and
 * masking through @ref setMask. `sub` names the base class so a registry can
 * still be addressed by its field-table identity (`X::sub`, `hasFieldsV`).
 *
 * @tparam Base The registry struct deriving from this one (CRTP); it is also
 *              the registry's identity, standing in for the enum the old
 *              macro layer used to name its fields.
 */
template <typename Base>
class Registry : public ConfigRegistryFlag
{
public:
    using sub  = Registry;
    using type = Base;

    /**
     * @brief The callbacks object @p Base's .cpp filled in, or nullptr when it defines none.
     *
     * Defined beside that object (`const [: config::hooksOf<^^Base>() :] cb = {...}`,
     * then `return &cb;`) -- the one line tying a registry to its hooks. Declared
     * here rather than in @p Base so no registry header mentions it, and left
     * undefined for a registry with no annotated callbacks, since nothing odr-uses it.
     */
    static const void* callbacksBlob();

    /// @brief The validators object @p Base's .cpp filled in; @ref callbacksBlob otherwise.
    static const void* validatorsBlob();

    /**
     * @brief Number of config fields @p Base declares.
     *
     * A consteval function rather than a constant: the base class is
     * instantiated while @p Base is still incomplete, so the answer cannot be
     * computed until a member is actually used.
     */
    static consteval size_t fieldCount()
    {
        return refl::fieldCount<Base>();
    }

    /// @brief Type of the field at index @p I, in declaration order.
    template <std::size_t I>
    using FieldTypeAt = refl::FieldTypeAt<Base, I>;

    /// @brief Type of the field named by member pointer @p M.
    template <auto M>
    using FieldType = refl::FieldTypeAt<Base, refl::fieldIndexV<Base, M>>;

    Registry() = default;
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    ~Registry()
    {
        if (inherited)
            inherited->unregisterDerived(this);
        for (Registry* child : derived)
        {
            child->clearMaskFields();
            child->inherited = nullptr;
        }
    }

    /**
     * @brief Gets this registry's own context provider (call `.set(this)` from the owner).
     *
     * @return Reference to this registry's own context provider.
     */
    config::Context& context() const noexcept { return ctxProvider; }

    /**
     * @brief Returns the accessor for the field named by member pointer @p M.
     *
     *     ospf.get<&OspfRegistry::AREA_TYPE>()
     *
     * The pointer is the whole name: reflection recovers the field's index,
     * type, name and hooks from the member itself, so no enum stands between
     * the caller and the field.
     *
     * @tparam M Pointer to one of @p Base's config field members.
     * @return An accessor object or reference for the requested field.
     */
    template <auto M>
    decltype(auto) get() noexcept;

    /// @brief Const overload of @ref get(); returns a const accessor.
    template <auto M>
    decltype(auto) get() const noexcept;

    /**
     * @brief Gets the copy of the field named by @p M in the registry this one masks against.
     *
     * @tparam M Pointer to one of @p Base's config field members.
     * @return Pointer to that field, or nullptr when this registry is not masked.
     */
    template <auto M>
    FieldTypeAt<refl::fieldIndexV<Base, M>>* getInherited() noexcept
    {
        if (inherited)
            return &inherited->template getValue<M>();
        return nullptr;
    }

    /// @brief Const overload of @ref getInherited().
    template <auto M>
    const FieldTypeAt<refl::fieldIndexV<Base, M>>* getInherited() const noexcept
    {
        if (inherited)
            return &inherited->template getValue<M>();
        return nullptr;
    }

    /**
     * @brief Gets the field named by @p M (mutable).
     *
     * @tparam M Pointer to one of @p Base's config field members.
     * @return Reference to the field object
     */
    template <auto M>
    decltype(auto) getValue() noexcept
    {
        return refl::fieldOf<Base, refl::fieldIndexV<Base, M>>(*static_cast<Base*>(this));
    }

    /// @brief Gets the field named by @p M (const).
    template <auto M>
    const FieldTypeAt<refl::fieldIndexV<Base, M>>& getValue() const noexcept
    {
        return refl::fieldOf<Base, refl::fieldIndexV<Base, M>>(*static_cast<const Base*>(this));
    }

    /**
     * @brief Gets the field at index @p I (mutable).
     *
     * The index-addressed counterpart of @ref getValue, for the machinery that
     * walks a registry's fields by position rather than naming one.
     *
     * @tparam I Zero-based field index, in declaration order.
     */
    template <std::size_t I>
    decltype(auto) getValueAt() noexcept
    {
        return refl::fieldOf<Base, I>(*static_cast<Base*>(this));
    }

    /// @brief Gets the field at index @p I (const).
    template <std::size_t I>
    const FieldTypeAt<I>& getValueAt() const noexcept
    {
        return refl::fieldOf<Base, I>(*static_cast<const Base*>(this));
    }

    /// @brief Returns the accessor for the field at index @p I; @ref wrapField in FieldAccessor.hpp.
    template <std::size_t I>
    decltype(auto) getAt() noexcept;

    /**
     * @brief The default a field was declared with.
     *
     * @tparam M Pointer to one of @p Base's config field members.
     */
    template <auto M>
    FieldTypeAt<refl::fieldIndexV<Base, M>>::type getDefault() const noexcept
    requires IsAtomicField<FieldTypeAt<refl::fieldIndexV<Base, M>>>
    {
        return getValue<M>().defaultValue();
    }

    /// @brief Checks whether this registry currently masks against another.
    bool isMasked() const noexcept
    {
        return inherited != nullptr;
    }

    /**
     * @brief (Re-)masks every maskable field against `mask`, or clears masking.
     *
     * @param mask Pointer to the new mask/parent registry, or `nullptr` to clear.
     */
    void setMask(Registry* mask)
    {
        if (inherited && inherited != mask)
            inherited->unregisterDerived(this);
        applyMask(mask, std::make_index_sequence<fieldCount()>{});
        if (mask && mask != inherited)
            mask->registerDerived(this);
        inherited = mask;
    }

    /// @brief Clears masking against the current parent, if any.
    void removeMask()
    {
        if (!inherited)
            return;
        clearMaskFields();
        inherited->unregisterDerived(this);
        inherited = nullptr;
    }

    /**
     * @brief Rebinds `parent` to point at the owning registry.
     *
     * @param p Pointer to the owning registry, type-erased into `utils::Any`.
     */
    void setParent(utils::Any p) noexcept
    {
        parent = p;
    }

    /**
     * @brief Recovers the owning object pointer stashed by @ref setParent.
     *
     * @tparam P Expected owner type; must match the type the pointer was stored as.
     * @return Pointer to the owner, cast back to `P*`.
     * @throws std::runtime_error if @p P does not match the stored type.
     */
    template <typename P>
    P* resolveParent()
    {
        if (parent.type() != typeid(P*))
            throw std::runtime_error("Parent type mismatch");
        return utils::Any::cast<P*>(parent);
    }

    /**
     * @brief Invokes field @p I's hook, then cascades to every derived registry masking against it.
     *
     * @tparam I   Index of the field being applied.
     * @param derivedCall True when this call is itself a cascade from a
     *                    parent's runApplier, rather than the original call.
     */
    template <std::size_t I, typename... Args>
    void runApplier(bool derivedCall, Args&&... args)
    {
        using F = FieldTypeAt<I>;

        if constexpr (refl::isCallback<Base, I>())
            if (ctxProvider.hasValue())
                callbackAt<I>()(ctxProvider, std::forward<Args>(args)...);

        if constexpr (IsMaskable<F>)
        {
            for (Registry* ctx : derived)
            {
                const F& derivedField = ctx->template getValueAt<I>();
                if (derivedCall && derivedField.getState() != FieldState::INHERIT)
                    continue;
                ctx->template runApplier<I>(true, std::forward<Args>(args)...);
            }
        }
    }

    /**
     * @brief Runs field @p I's validator against a candidate value, if one is configured.
     *
     * @tparam I Index of the field being validated.
     * @param type Candidate value, passed by reference so the validator may
     *             normalize it in place as well as accept/reject it.
     * @return True when there is no validator, or the validator accepts @p type.
     */
    template <std::size_t I, typename T>
    bool runValidator(T& type)
    {
        if constexpr (refl::isValidator<Base, I>())
            if (ctxProvider.hasValue())
                return validatorAt<I>()(ctxProvider, type);
        return true;
    }

    /**
     * @brief Invokes @p f on the single field at runtime index @p idx.
     *
     * @tparam F Callable accepting any one of the registry's field types.
     * @param idx Zero-based field index, in declaration order.
     * @param f   Visitor invoked with a reference to the selected field.
     */
    template <typename F>
    void visit(size_t idx, F&& f)
    {
        visitImpl(idx, std::forward<F>(f), std::make_index_sequence<fieldCount()>{});
    }

    mutable std::mutex mu; ///< Synchronization mutex for concurrent field access.

    /// @brief The node whose value named this registry's own owning key, when it is an owned-list child.
    uint32_t keyCommandIndex = NO_COMMAND_INDEX;

private:
    /**
     * @brief The callback field @p I's `.cpp` supplied.
     *
     * The object is a struct of function pointers in field order, so the entry
     * is the field's ordinal among the callbacks (not its field index), read as
     * a pointer rather than cast to a type only one translation unit completes.
     */
    template <std::size_t I>
    static auto callbackAt() noexcept
    {
        using Sig = typename HookSig<FieldTypeAt<I>>::Apply;
        constexpr std::size_t k = refl::annotationOrdinal<Base, I, ^^refl::CB>();
        Sig fn;
        std::memcpy(&fn, static_cast<const void* const*>(Base::callbacksBlob()) + k, sizeof(fn));
        return fn;
    }

    /// @brief The validator field @p I's `.cpp` supplied; @ref callbackAt otherwise.
    template <std::size_t I>
    static auto validatorAt() noexcept
    {
        using Sig = typename HookSig<FieldTypeAt<I>>::Validate;
        constexpr std::size_t k = refl::annotationOrdinal<Base, I, ^^refl::VB>();
        Sig fn;
        std::memcpy(&fn, static_cast<const void* const*>(Base::validatorsBlob()) + k, sizeof(fn));
        return fn;
    }

    /**
     * @brief Points each maskable field's `mask` pointer at `mask`'s field, or clears it.
     */
    template <size_t... I>
    void applyMask(Registry* mask, std::index_sequence<I...>) noexcept
    {
        ([&]<size_t Index>() {
            using Field = refl::FieldTypeAt<Base, Index>;
            auto& local = refl::fieldOf<Base, Index>(*static_cast<Base*>(this));
            if constexpr (IsMaskable<Field>)
            {
                const Field* parentField =
                    mask ? &refl::fieldOf<Base, Index>(*static_cast<Base*>(mask)) : nullptr;
                local.setMask(parentField);
            }
        }.template operator()<I>(), ...);
    }

    /// @brief Clears every maskable field's `mask` pointer.
    void clearMaskFields() noexcept
    {
        clearMaskImpl(std::make_index_sequence<fieldCount()>{});
    }

    template <size_t... I>
    void clearMaskImpl(std::index_sequence<I...>) noexcept
    {
        ([&]<size_t Index>() {
            using Field = refl::FieldTypeAt<Base, Index>;
            auto& local = refl::fieldOf<Base, Index>(*static_cast<Base*>(this));
            if constexpr (requires(Field& f) { f.clearMask(); })
                local.clearMask();
        }.template operator()<I>(), ...);
    }

    void registerDerived(Registry* ctx)
    {
        derived.push_back(ctx);
    }

    void unregisterDerived(Registry* ctx)
    {
        derived.erase(std::find(derived.begin(), derived.end(), ctx));
    }

    template <typename F, std::size_t... Is>
    void visitImpl(size_t idx, F&& f, std::index_sequence<Is...>)
    {
        ((idx == Is ? (void)f(this->template getAt<Is>()) : void()), ...);
    }

    mutable utils::Any ctxProvider;              ///< Context provider notified by field appliers.
    utils::Any parent;                           ///< Type-erased pointer to the owning object.
    Registry* inherited{nullptr};                ///< Parent registry for field inheritance, or nullptr.
    std::vector<Registry*> derived;              ///< Registries masking against this one.
};
}

#endif // CONFIG_REGISTRY_HPP
