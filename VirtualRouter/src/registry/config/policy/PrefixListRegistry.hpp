/**
 * @file PrefixListRegistry.hpp
 * @brief Prefix-list configuration schema (permit/deny ordered prefix entries).
 * @ingroup CONFIG_POLICY
 */

#ifndef PREFIX_LIST_REGISTRY_HPP
#define PREFIX_LIST_REGISTRY_HPP

#include <IPAddress.h>

#include "registry/config/ConfigTypes.hpp"
#include "registry/config/ConfigRegistry.hpp"

namespace config
{
/**
 * @brief Fields for a named prefix-list entry set.
 * @ingroup CONFIG_POLICY
 */
enum class PrefixList
{
    DESCRIPTION, ///< Human-readable description of this prefix-list.
    PERMIT,      ///< Ordered permit entries: (seq, prefix, ge, le).
    DENY,        ///< Ordered deny entries: (seq, prefix, ge, le).
    COUNT
};

template <types::IsIPPrefix P>
struct PrefixListFields : FieldTuple<
    ValueField<std::string>,
    ListField<std::tuple<uint32_t, IGNOR(P), IGNOR(uint8_t), IGNOR(uint8_t)>>,
    ListField<std::tuple<uint32_t, IGNOR(P), IGNOR(uint8_t), IGNOR(uint8_t)>>
> {};

/**
 * @brief Registry slot for one named prefix-list (IPv4 or IPv6).
 * @ingroup CONFIG_POLICY
 *
 * Each entry tuple is `(sequence, prefix, ge, le)` where `ge`/`le` constrain
 * the matched prefix length range relative to the base prefix.
 *
 * Declares its own constructors rather than `using ConfigRegistry<...>::ConfigRegistry;`
 * so they are ordinary members instead of an inherited-constructor thunk --
 * see the comment on CONFIG_REGISTRY_EXTERN (ConfigBuilder.hpp) for why that
 * distinction matters for extern template. PrefixListRegistry is itself a
 * template (on the prefix family), unlike every other registry
 * DEFINE_CONFIG_REGISTRY defines, so it can't go through that macro and
 * repeats the same shape by hand here.
 *
 * @tparam P  Prefix type — either `types::IPv4Prefix` or `types::IPv6Prefix`.
 */
template <types::IsIPPrefix P>
struct PrefixListRegistry : ConfigRegistry<PrefixListRegistry<P>, PrefixList, PrefixListFields<P>>
{
    using sub = ConfigRegistry<PrefixListRegistry<P>, PrefixList, PrefixListFields<P>>;
    PrefixListRegistry();
    ~PrefixListRegistry();
private:
    template <typename T, typename K, auto A, auto V> friend class OwnedListField;
    template <IsOwnedListField> friend class OwnedListFieldAccessor;
    explicit PrefixListRegistry(utils::Any& p) noexcept;
    PrefixListRegistry(utils::Any& p, sub& mask);
};

/**
 * @brief extern template declarations for PrefixListRegistry<P>'s constructors,
 * destructor, removeMask() and setMask(), one per prefix family actually used.
 *
 * Declared right after the type itself so this reaches every translation unit
 * that includes this header directly, not just ones walking the whole
 * CONFIG_ID_LIST -- see the comment on CONFIG_REGISTRY_EXTERN (ConfigBuilder.hpp).
 *
 * @see PrefixListRegistry.cpp, which defines these.
 */
extern template PrefixListRegistry<types::IPv4Prefix>::PrefixListRegistry();
extern template PrefixListRegistry<types::IPv4Prefix>::~PrefixListRegistry();
extern template PrefixListRegistry<types::IPv4Prefix>::PrefixListRegistry(utils::Any&);
extern template void PrefixListRegistry<types::IPv4Prefix>::sub::removeMask();
extern template void PrefixListRegistry<types::IPv4Prefix>::sub::setMask(PrefixListRegistry<types::IPv4Prefix>::sub::sub*);

extern template PrefixListRegistry<types::IPv6Prefix>::PrefixListRegistry();
extern template PrefixListRegistry<types::IPv6Prefix>::~PrefixListRegistry();
extern template PrefixListRegistry<types::IPv6Prefix>::PrefixListRegistry(utils::Any&);
extern template void PrefixListRegistry<types::IPv6Prefix>::sub::removeMask();
extern template void PrefixListRegistry<types::IPv6Prefix>::sub::setMask(PrefixListRegistry<types::IPv6Prefix>::sub::sub*);

/**
 * @brief extern template declarations for get<F>()/getValue<F>()/getInherited<F>(),
 * one per field, per prefix family: each field's accessor is its own member
 * template instantiation, the same way CONFIG_FIELD_INSTANTIATE_ENTRY
 * (ConfigBuilder.hpp) handles every other registry. PrefixList has no
 * AtomicField, so no getDefault<F>() to declare.
 *
 * @see PrefixListRegistry.cpp, which defines these.
 */
#define PREFIX_LIST_FIELD_EXTERN(P, F) \
    extern template decltype(auto) PrefixListRegistry<P>::sub::get<PrefixList::F>(); \
    extern template decltype(auto) PrefixListRegistry<P>::sub::get<PrefixList::F>() const; \
    extern template decltype(auto) PrefixListRegistry<P>::sub::getValue<PrefixList::F>(); \
    extern template const PrefixListRegistry<P>::sub::FieldTypeAt<PrefixList::F>& PrefixListRegistry<P>::sub::getValue<PrefixList::F>() const; \
    extern template PrefixListRegistry<P>::sub::FieldTypeAt<PrefixList::F>* PrefixListRegistry<P>::sub::getInherited<PrefixList::F>(); \
    extern template const PrefixListRegistry<P>::sub::FieldTypeAt<PrefixList::F>* PrefixListRegistry<P>::sub::getInherited<PrefixList::F>() const;

PREFIX_LIST_FIELD_EXTERN(types::IPv4Prefix, DESCRIPTION)
PREFIX_LIST_FIELD_EXTERN(types::IPv4Prefix, PERMIT)
PREFIX_LIST_FIELD_EXTERN(types::IPv4Prefix, DENY)

PREFIX_LIST_FIELD_EXTERN(types::IPv6Prefix, DESCRIPTION)
PREFIX_LIST_FIELD_EXTERN(types::IPv6Prefix, PERMIT)
PREFIX_LIST_FIELD_EXTERN(types::IPv6Prefix, DENY)

#undef PREFIX_LIST_FIELD_EXTERN
}

#endif // PREFIX_LIST_REGISTRY_HPP
