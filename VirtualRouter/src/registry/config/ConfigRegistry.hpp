/**
 * @file ConfigRegistry.hpp
 * @brief Hierarchical configuration registry: field storage, inheritance, and masking.
 * @ingroup CONFIG
 */

#ifndef CONFIG_REGISTRY_HPP
#define CONFIG_REGISTRY_HPP

#include <tuple>
#include <utility>
#include <cstddef>
#include <mutex>
#include <stdexcept>
#include <RCU.hpp>
#include <Any.hpp>

#include "registry/config/ConfigTypes.hpp"

namespace config
{
enum class Global;

/**
 * @brief Convert enum value to zero-based index for array/tuple access.
 *
 * @tparam E Enum constant
 * @return Constexpr size_t equal to static_cast<size_t>(E)
 */
template <auto E>
inline constexpr size_t toIndex = static_cast<size_t>(E);

/**
 * @brief Empty base tag that identifies a type as a `ConfigRegistry` specialization.
 *
 * All `ConfigRegistry<ENUM, Fields...>` instances inherit from this struct so that
 * the `IsConfigRegistry` concept can detect them without depending on the full
 * template parameter list.
 */
struct ConfigRegistryFlag {};

template <typename T>
concept IsConfigRegistry =
    std::derived_from<T, ConfigRegistryFlag>;

template <typename T>
concept IsConfigRegistryWrapper =
    requires(T& object) {
        []<typename ENUM, typename... Fields>
        (ConfigRegistry<T, ENUM, Fields...>&) {}(object);
    };

template <typename T>
concept IsFieldTuple =
    requires(T* obj) { []<typename... Fields>(FieldTuple<Fields...>*){}(obj); };

/**
 * @brief Declares the field list for a @ref ConfigRegistry as a named base class.
 *
 * Registries name their fields by deriving from this rather than passing the
 * pack to @ref ConfigRegistry directly, so that one field list can be shared by
 * several registries and matched by the @ref IsFieldTuple concept.
 *
 * @tparam Field Field types in enum order; position `i` must correspond to
 *               enum constant `i` of the owning registry's ENUM.
 */
template <typename ...Field>
struct FieldTuple
{
    using Type = std::tuple<Field...>; ///< The underlying tuple the registry stores.
};

/**
 * @class ConfigRegistry
 * @brief Hierarchical configuration registry with field masking and inheritance.
 *
 * Template-based registry that stores typed configuration fields indexed by an enum.
 * Supports parent-child relationships where children inherit parent field values
 * via masking. All fields are stored in a tuple and accessed by enum constant.
 *
 * ## Architecture
 * - **Field tuple**: Each enum value corresponds to one field in the tuple
 * - **Inheritance**: Child registries can inherit from parent, with fields masked
 * - **Placement-constructed storage**: Fields are non-movable (they hold
 *   `std::atomic` members), so the tuple is placement-constructed directly
 *   into raw storage rather than built as a temporary; see @ref makeFields
 * - **Thread-safe**: Mutex protects concurrent field access/modification
 *
 * ## Type requirements
 * - `ENUM`: Enum class with `COUNT` as last value (field count)
 * - `Fields...`: Variadic field types (AtomicField, OptionalAtomicField, etc.)
 *
 * ## Compile-time checks
 * - Number of Fields must equal ENUM::COUNT
 * - Field indices must match their tuple positions
 * - Each AtomicField must have a default value in RegistryDefaultTable
 *
 * @tparam ENUM Enum type for field indexing
 * @tparam Fields Tuple of field types (one per enum value)
 *
 * @see ConfigTypes.hpp, ConfigDefaultTable.hpp
 */
template <typename Base, typename ENUM, typename Fields>
class ConfigRegistry : public ConfigRegistryFlag
{
public:
    static_assert(IsFieldTuple<Fields>, "Must be a FieldTuple type.");

    using sub     = ConfigRegistry;
    using type    = ENUM;

    // Meta tuple: used ONLY for compile-time checks / type indexing.
    /// Type alias for the field tuple (for type checking only, not storage).
    using FieldTuple = Fields::Type;

    template <ENUM i>
    using FieldTypeAt = std::tuple_element_t<static_cast<size_t>(i), FieldTuple>;

    static_assert(std::tuple_size_v<FieldTuple> == config::toIndex<ENUM::COUNT>);

    ConfigRegistry()
        : ctxProvider(),
          fields(makeFields(std::make_index_sequence<std::tuple_size_v<FieldTuple>>{})),
          parent(this)
    {}

    ~ConfigRegistry()
    {
        removeMask();
        for (ConfigRegistry* sub : std::vector(derived))
            sub->removeMask();
        std::destroy_at(&fields);
    }

    template <ENUM F>
    FieldTypeAt<F>::type getDefault() const noexcept
    requires IsAtomicField<FieldTypeAt<F>>
    {
        return Entry<ENUM, F>::template get<typename FieldTypeAt<F>::type>();
    }

    /**
     * @brief Gets this registry's own context provider (call `.set(this)` from the owner).
     *
     * Every registry instance owns an independent @ref config::Context "Context"; it is
     * @b not shared with or inherited from a masked parent/base registry
     * (the masking constructor only copies it once, at construction, as a
     * convenience default) nor from an enclosing registry when this instance
     * lives inside a `RegistryContainer` field. Whatever object logically
     * owns this specific registry must call `context().set(this)` on it
     * directly for its fields' appliers to fire. See the file-level comment
     * above for the full masking-vs-context distinction.
     *
     * @return Reference to this registry's own context provider.
     */
    config::Context& context() const noexcept { return ctxProvider; }

    /**
     * @brief Returns a typed accessor for the field identified by enum constant `F`.
     *
     * The returned accessor type depends on the underlying field kind:
     * - `AtomicField`         → `AtomicFieldAccessor<F>`
     * - `OptionalAtomicField` → `OptionalAtomicFieldAccessor<F>`
     * - `ValueField`          → `ValueFieldAccessor<F>`
     * - `ListField`           → `ListFieldAccessor<F>`
     * - `OwnedListField`      → `OwnedListFieldAccessor<F>`
     * - `RegistryContainer`   → direct reference to the contained value
     *
     * Accessors carry the context provider and applier pointer so that `set()`/
     * `unset()` fire the live-notification callback automatically.
     *
     * @tparam F Enum constant identifying the field.
     * @return An accessor object or reference for the requested field.
     */
    template <ENUM F>
    decltype(auto) get() noexcept;

    /**
     * @brief Const overload of @ref get(); returns a const accessor.
     *
     * @tparam F Enum constant identifying the field.
     * @return A const accessor object or reference for the requested field.
     */
    template <ENUM F>
    decltype(auto) get() const noexcept;

    /**
     * @brief Gets the mask-time parent's copy of field `F` (mutable).
     *
     * @warning `base` reflects only the mask passed to the *constructor*.
     * `setMask()` (called post-construction to re-point or clear masking,
     * e.g. `NeighborConfigs::setPeerGroup`) updates each field's own `mask`
     * pointer via `applyMask()` but does @b not update `base`. If `setMask()`
     * has been called since construction, `base` may be stale/out of sync
     * with what the fields actually mask against -- currently unused
     * elsewhere in the codebase, so this has not surfaced as a live bug, but
     * do not rely on it after a `setMask()` call without first reconciling
     * the two.
     *
     * @tparam F Enum constant identifying the field
     * @return Const reference to the field value
     */
    template <ENUM F>
    FieldTypeAt<F>* getInherited() noexcept
    {
        if (inherited)
            return &inherited->getValue<F>();
        return nullptr;
    }

    /**
     * @brief Gets the mask-time parent's copy of field `F` (const).
     *
     * @warning See the mutable overload above -- `base` can go stale relative
     * to the per-field `mask` pointers after a post-construction `setMask()`.
     *
     * @tparam F Enum constant identifying the field
     * @return Const reference to the field value
     */
    template <ENUM F>
    const FieldTypeAt<F>* getInherited() const noexcept
    {
        if (inherited)
            return &inherited->getValue<F>();
        return nullptr;
    }

    /**
     * @brief Gets a field by enum constant (mutable).
     *
     * @tparam F Enum constant identifying the field
     * @return Reference to the field value
     */
    template <ENUM F>
    decltype(auto) getValue() noexcept
    {
        constexpr size_t I = config::toIndex<F>;
        return (std::get<I>(fields));
    }

    /**
     * @brief Gets a field by enum constant (const).
     *
     * @tparam F Enum constant identifying the field
     * @return Const reference to the field value
     */
    template <ENUM F>
    const FieldTypeAt<F>& getValue() const noexcept
    {
        constexpr size_t I = config::toIndex<F>;
        return (std::get<I>(fields));
    }

    /**
     * @brief Checks whether this registry was constructed with a mask parent.
     *
     * @warning Reflects `base`, which is set only by the constructors and is
     * @b not updated by `setMask()`. See the `@warning` on `getInherited()`.
     *
     * @return True if this registry was constructed via the masking
     * constructor (`ConfigRegistry(P&, ConfigRegistry&)`).
     */
    bool isMasked() const noexcept
    {
        return inherited != nullptr;
    }

    /**
     * @brief (Re-)masks every maskable field against `mask`, or clears masking.
     *
     * For each field whose type exposes `setMask(const Field*)`, points that
     * field's `mask` pointer at the corresponding field in `mask` (or clears
     * it to `nullptr` when `mask == nullptr`, e.g. detaching a neighbor from
     * its peer group). Subsequent `load()` calls on an `INHERIT`-state field
     * walk this new pointer. Locally-overridden (`CANNED`) field values are
     * untouched -- masking only affects fields currently deferring to a
     * parent, it never resets an existing override back to inherited.
     *
     * @note This only rewires per-field value inheritance. It does @b not
     * touch `ctxProvider` (this registry keeps notifying whatever owner
     * already called `context().set(...)` on it, regardless of which
     * template it now masks against) and does @b not update `base` (see the
     * `@warning` on `isMasked()`/`getInherited()`).
     *
     * @param mask Pointer to the new mask/parent ConfigRegistry, or `nullptr` to
     * clear masking (all `INHERIT` fields fall back to their own defaults).
     */
    void setMask(ConfigRegistry* mask)
    {
        if (inherited && inherited != mask)
            inherited->unregisterDerived(this);
        applyMask(mask, std::make_index_sequence<std::tuple_size_v<FieldTuple>>{});
        if (mask && mask != inherited)
            mask->registerDerived(this);
        inherited = mask;
    }

    /**
     * @brief Clears masking against the current parent, if any.
     *
     * Resets every `INHERIT`-state field to its own default and unregisters
     * this registry from its (former) parent's derived list. A no-op if
     * `inherited` is already `nullptr`.
     */
    void removeMask()
    {
        if (!inherited)
            return;
        removeMask(std::make_index_sequence<std::tuple_size_v<FieldTuple>>{});
        inherited->unregisterDerived(this);
        inherited = nullptr;
    }

    /**
     * @brief Rebinds `parent` to point at the owning registry.
     *
     * `RegistryContainer`/`OptionalRegistryContainer` fields default-construct
     * their contained registry with no knowledge of what owns them, so
     * `resolveParent()` on a fresh container child would always throw. Callers
     * that hand out such a child (see `ConfigRegistry::get()`) call this first to
     * wire it up, matching what `OwnedListFieldAccessor::emplaceBack()` does
     * for map-backed children.
     *
     * @param p Pointer to the owning registry, type-erased into `utils::Any`.
     */
    void setParent(utils::Any p) noexcept
    {
        parent = p;
    }

    template <typename P>
    P* resolveParent()
    {
        if (parent.type() != typeid(P*))
            throw std::runtime_error("Parent type mismatch");
        return utils::Any::cast<P*>(parent);
    }

    /**
     * @brief Invokes field `EF`'s applier, then cascades to every derived registry masking against it.
     *
     * Called from an accessor's `set()`/`unset()` after the value itself is
     * written; @p args are whatever that applier's signature needs (the new
     * value, an add/remove flag for a list, ...). Cascading stops at a derived
     * registry whose own copy of `EF` is `CANNED` -- an override shadows the
     * parent, so the parent's new value has nothing to say about it -- unless
     * @p derivedCall is false, meaning this is the original (non-cascaded)
     * call on the field that actually changed, which always fires regardless
     * of its own state.
     *
     * @tparam EF   Field being applied.
     * @param derivedCall True when this call is itself a cascade from a
     *                    parent's runApplier, rather than the original call.
     */
    template <ENUM EF, typename... Args>
    void runApplier(bool derivedCall, Args&&... args)
    {
        using F = FieldTypeAt<EF>;
        if (ctxProvider.hasValue())
        {
            if constexpr (RequiresContext<F>)
                getValue<EF>().applierImpl(ctxProvider, std::forward<Args>(args)...);
        }
        if constexpr (IsMaskable<F>)
        {
            for (ConfigRegistry* ctx : derived)
            {
                F& derivedField = ctx->template getValue<EF>();
                if (derivedCall && derivedField.state.load(std::memory_order_relaxed) != FieldState::INHERIT)
                    continue;
                ctx->template runApplier<EF>(true, std::forward<Args>(args)...);
            }
        }
    }

    /**
     * @brief Runs field `EF`'s validator against a candidate value, if one is configured.
     *
     * Called before a write actually lands, so a false return must stop the
     * write rather than merely being logged. No cascade to derived
     * registries -- unlike @ref runApplier, a validator only ever runs
     * against the field a session is actually writing.
     *
     * @tparam EF Field being validated.
     * @param type Candidate value, passed by reference so the validator may
     *             normalize it in place as well as accept/reject it.
     * @return True when there is no validator, or the validator accepts @p type.
     */
    template <ENUM EF, typename T>
    bool runValidator(T& type)
    {
        using F = FieldTypeAt<EF>;
        if constexpr (RequiresValidation<F>)
        {
            if (ctxProvider.hasValue())
                return getValue<EF>().validatorImpl(ctxProvider, type);
        }
        return true;
    }

    /**
     * @brief Invokes @p f on the single field at runtime index @p idx.
     *
     * Bridges a runtime index to the compile-time `get<ENUM>()` accessors, so
     * callers that only know a field number (grammar dispatch, serialisation)
     * can reach a typed field. @p f is called at most once; an out-of-range
     * @p idx is silently a no-op.
     *
     * @tparam F Callable accepting any one of the registry's field types.
     * @param idx Zero-based field index, matching the ENUM constant's value.
     * @param f   Visitor invoked with a reference to the selected field.
     */
    template <typename F>
    void visit(size_t idx, F&& f)
    {
        visitImpl(idx, std::forward<F>(f), std::make_index_sequence<std::tuple_size_v<FieldTuple>>{});
    }

    mutable std::mutex mu; ///< Synchronization mutex for concurrent field access.

    /**
     * @brief Automatically initialises every unbound @ref RegistryContainer field.
     *
     * Called by @ref RegistryDatabase immediately after a new slot is constructed
     * so that each `RegistryContainer<U>` receives its own registry slot without
     * requiring a separate `emplace()` call at the use site.
     *
     * @note The nested `U` created here is a brand-new, independent
     * `ConfigRegistry` with its own blank `ctxProvider` -- it is not related to
     * this (enclosing) registry's masking or context in any way. If fields
     * inside that nested registry need live notification, its owner must
     * call `.context().set(owner)` on it directly; nothing here does that
     * automatically.
     *
     * @tparam Entries  Pack of all entry types registered in the database.
     * @param  db       The owning database used to allocate child slots.
     */
    template <typename... Entries>
    void initContainers(RegistryDatabase<Entries...>& db)
    {
        initContainersImpl(db, std::make_index_sequence<std::tuple_size_v<FieldTuple>>{});
    }

    /**
     * @brief Returns the context provider for this registry.
     *
     * Accessor constructors call this to obtain the provider reference so that
     * `set()`/`unset()` can fire the applier callback when a live context is
     * registered. Exposed as public so that the accessor implementation in
     * FieldAccessor.hpp can reach it without friendship.
     *
     * @return Reference to this registry's own @ref config::Context "Context".
     */
    utils::Any& getProvider()
    {
        return ctxProvider;
    }

private:
    template <typename T, typename K, auto A, auto V>
    friend class OwnedListField;

    template <IsOwnedListField>
    friend class OwnedListFieldAccessor;

    friend Base;

    /**
     * @brief Constructs a root registry with no parent.
     *
     * Initializes all fields with default values from RegistryDefaultTable.
     *
     * @param p Owner of this registry, retained for scope traversal.
     */
    explicit ConfigRegistry(utils::Any& p) noexcept
        : ctxProvider(),
          fields(makeFields(std::make_index_sequence<std::tuple_size_v<FieldTuple>>{})),
          parent(p)
    {}

    /**
     * @brief Constructs a child registry that inherits from a parent.
     *
     * All fields are initialized and then masked with parent field values.
     * Child can override parent values on a per-field basis.
     *
     * @note `ctxProvider(mask.ctxProvider)` copies the mask's context pointer
     * as a one-time construction-time default only -- it is not a live link.
     * In practice this copy is almost always immediately overwritten: the
     * real owner of this new registry (e.g. a `Neighbor`) is expected to call
     * `context().set(this)` right after construction, which is what actually
     * makes appliers fire against the correct owner. See the file-level
     * comment for why masking and context must not be conflated.
     *
     * @param p Owner of this registry, retained for scope traversal.
     * @param mask Registry of the same type whose values are inherited.
     */
    ConfigRegistry(utils::Any& p, ConfigRegistry& mask)
        : ctxProvider(mask.ctxProvider),
          fields(makeFields(std::make_index_sequence<std::tuple_size_v<FieldTuple>>{})),
          parent(p),
          inherited(&mask)
    {
        applyMask(inherited, std::make_index_sequence<std::tuple_size_v<FieldTuple>>{});
    }

    template <typename... Entries, size_t... I>
    void initContainersImpl(RegistryDatabase<Entries...>& db, std::index_sequence<I...>)
    {
        ([&]<size_t Index>() {
            using F = std::tuple_element_t<Index, FieldTuple>;
            if constexpr (IsRefContainer<F> || IsOptionalRefContainer<F>)
                db.autoInit(std::get<Index>(fields));
        }.template operator()<I>(), ...);
    }

    template <typename F, ENUM EF>
    static auto createField()
    {
        return std::tuple{std::in_place_type<Base>, std::in_place_index<config::toIndex<EF>>};
    }

    /**
     * @brief Placement-constructs one field directly into its tuple slot.
     *
     * Field types (AtomicField, ListField, OwnedListField, ...) hold `std::atomic`
     * members, so they are neither copyable nor movable and cannot be built as a
     * temporary and then placed into the tuple -- each one must be constructed
     * in its final address to begin with.
     */
    template <size_t I>
    void constructField(FieldTuple* tup)
    {
        using F = std::tuple_element_t<I, FieldTuple>;
        F* slot = &std::get<I>(*tup);
        std::apply(
            [&](auto&&... args) { std::construct_at(slot, std::forward<decltype(args)>(args)...); },
            createField<F, static_cast<ENUM>(I)>());
    }

    /**
     * Placement-constructs `fieldStorage` as a `FieldTuple` and binds `fields`
     * to it, then constructs every element in place. Called from every
     * constructor's initializer list, before the body runs.
     */
    template <size_t... I>
    FieldTuple& makeFields(std::index_sequence<I...>) noexcept
    {
        FieldTuple* tup = std::launder(reinterpret_cast<FieldTuple*>(fieldStorage));
        (constructField<I>(tup), ...);
        return *tup;
    }

    /**
     * @brief Points each maskable field's `mask` pointer at `mask`'s field, or clears it.
     *
     * Only touches fields whose type exposes `setMask(const Field*)` (atomic /
     * optional-atomic / value fields); other field kinds are left alone.
     * `mask == nullptr` clears every such field's `mask` pointer to `nullptr`
     * (the null check here must be on `mask`, the parameter -- not on this
     * object's own `parent`, which is set at construction and effectively
     * always non-null, so it can never signal "clear the mask").
     */
    template <size_t... I>
    void applyMask(ConfigRegistry* mask, std::index_sequence<I...>) noexcept
    {
        ([&]<size_t Index>() {
            using Field = std::tuple_element_t<Index, FieldTuple>;
            auto& local = std::get<Index>(fields);
            if constexpr (IsMaskable<Field>)
            {
                const Field* parentField =
                    mask ? &std::get<Index>(mask->fields) : nullptr;
                local.setMask(parentField);
            }
        }.template operator()<I>(), ...);
    }

    /**
     * @brief Clears every maskable field's `mask` pointer (fold expression over index_sequence).
     *
     * Companion to @ref applyMask, called by the public @ref removeMask() with
     * `mask` implicitly `nullptr` -- every `INHERIT`-state field then falls
     * back to its own default rather than a parent's value.
     */
    template <size_t... I>
    void removeMask(std::index_sequence<I...>) noexcept
    {
        ([&]<size_t Index>() {
            using Field = std::tuple_element_t<Index, FieldTuple>;
            auto& local = std::get<Index>(fields);
            if constexpr (requires(Field& f) { f.clearMask(); })
            {
                local.clearMask();
            }
        }.template operator()<I>(), ...);
    }

    /**
     * @brief Adds `ctx` to this registry's list of children masking against it.
     *
     * Called from @ref setMask when a child newly masks against this registry,
     * so @ref removeMask() (no-arg, on `this`) knows to cascade to `ctx` too.
     */
    void registerDerived(ConfigRegistry* ctx)
    {
        derived.push_back(ctx);
    }

    /**
     * @brief Removes `ctx` from this registry's list of children masking against it.
     *
     * Called from @ref setMask when a child stops masking against this
     * registry (re-masked elsewhere, or cleared). `ctx` must currently be
     * present in `derived`.
     */
    void unregisterDerived(ConfigRegistry* ctx)
    {
        derived.erase(std::find(
            derived.begin(),
            derived.end(),
            ctx
        ));
    }

    /// Visit
    template <typename F, std::size_t... Is>
    void visitImpl(size_t idx, F&& f, std::index_sequence<Is...>)
    {
        ((idx == Is ? (void)f(this->template get<static_cast<ENUM>(Is)>()) : void()), ...);
    }

    /// Context provider notified by field appliers; see @ref context().
    mutable utils::Any ctxProvider;

    /// Raw storage the field tuple is placement-constructed into; see @ref fields.
    alignas(FieldTuple) unsigned char fieldStorage[sizeof(FieldTuple)];

    /// Reference to the field tuple, laundered out of its raw storage above.
    FieldTuple& fields;

    /// Parent pointer, must point to the parent object
    utils::Any parent;

    /// Pointer to parent registry for field inheritance (nullptr if root).
    ConfigRegistry* inherited{nullptr};
    std::vector<ConfigRegistry*> derived;

public:
    /**
     * @brief The node whose value named this registry's own owning key, when
     * it is an owned-list field's child (an OSPF area, a BGP neighbor, ...).
     *
     * An owned-list key can be spelled more than one way -- an OSPF area id
     * as a plain number or dotted-decimal, both writing the same uint32_t --
     * and the raw key alone carries no memory of which. Set once at
     * @ref OwnedListFieldAccessor::emplaceBack, from the same node index a
     * plain field's own commandIndex already records; NO_COMMAND_INDEX for
     * every registry that is not such a child (the overwhelming majority).
     */
    uint32_t keyCommandIndex = NO_COMMAND_INDEX;
};
}

#endif // CONFIG_REGISTRY_HPP
