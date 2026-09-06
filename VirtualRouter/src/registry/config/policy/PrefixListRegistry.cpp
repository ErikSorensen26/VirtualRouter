// PrefixListRegistry.cpp

#include "PrefixListRegistry.hpp"
#include "registry/FieldAccessor.hpp"
#include "registry/serializer/ConfigSerializer.hpp"
#include <Any.hpp>

namespace config
{
template <types::IsIPPrefix P>
PrefixListRegistry<P>::PrefixListRegistry() = default;
template <types::IsIPPrefix P>
PrefixListRegistry<P>::~PrefixListRegistry() = default;
template <types::IsIPPrefix P>
PrefixListRegistry<P>::PrefixListRegistry(utils::Any& p) noexcept : sub(p) {}
template <types::IsIPPrefix P>
PrefixListRegistry<P>::PrefixListRegistry(utils::Any& p, sub& mask) : sub(p, mask) {}
}

template config::PrefixListRegistry<types::IPv4Prefix>::PrefixListRegistry();
template config::PrefixListRegistry<types::IPv4Prefix>::~PrefixListRegistry();
template config::PrefixListRegistry<types::IPv4Prefix>::PrefixListRegistry(utils::Any&);
template void config::PrefixListRegistry<types::IPv4Prefix>::sub::removeMask();
template void config::PrefixListRegistry<types::IPv4Prefix>::sub::setMask(config::PrefixListRegistry<types::IPv4Prefix>::sub::sub*);

template config::PrefixListRegistry<types::IPv6Prefix>::PrefixListRegistry();
template config::PrefixListRegistry<types::IPv6Prefix>::~PrefixListRegistry();
template config::PrefixListRegistry<types::IPv6Prefix>::PrefixListRegistry(utils::Any&);
template void config::PrefixListRegistry<types::IPv6Prefix>::sub::removeMask();
template void config::PrefixListRegistry<types::IPv6Prefix>::sub::setMask(config::PrefixListRegistry<types::IPv6Prefix>::sub::sub*);

#define PREFIX_LIST_FIELD_INSTANTIATE(P, F) \
    template decltype(auto) config::PrefixListRegistry<P>::sub::get<config::PrefixList::F>(); \
    template decltype(auto) config::PrefixListRegistry<P>::sub::get<config::PrefixList::F>() const; \
    template decltype(auto) config::PrefixListRegistry<P>::sub::getValue<config::PrefixList::F>(); \
    template const config::PrefixListRegistry<P>::sub::FieldTypeAt<config::PrefixList::F>& config::PrefixListRegistry<P>::sub::getValue<config::PrefixList::F>() const; \
    template config::PrefixListRegistry<P>::sub::FieldTypeAt<config::PrefixList::F>* config::PrefixListRegistry<P>::sub::getInherited<config::PrefixList::F>(); \
    template const config::PrefixListRegistry<P>::sub::FieldTypeAt<config::PrefixList::F>* config::PrefixListRegistry<P>::sub::getInherited<config::PrefixList::F>() const;

PREFIX_LIST_FIELD_INSTANTIATE(types::IPv4Prefix, DESCRIPTION)
PREFIX_LIST_FIELD_INSTANTIATE(types::IPv4Prefix, PERMIT)
PREFIX_LIST_FIELD_INSTANTIATE(types::IPv4Prefix, DENY)

PREFIX_LIST_FIELD_INSTANTIATE(types::IPv6Prefix, DESCRIPTION)
PREFIX_LIST_FIELD_INSTANTIATE(types::IPv6Prefix, PERMIT)
PREFIX_LIST_FIELD_INSTANTIATE(types::IPv6Prefix, DENY)

#undef PREFIX_LIST_FIELD_INSTANTIATE

template void config::serializer::ConfigSerializer::serialize<
    config::PrefixList, config::PrefixListRegistry<types::IPv4Prefix>>(config::PrefixListRegistry<types::IPv4Prefix>&);
template void config::serializer::ConfigSerializer::serialize<
    config::PrefixList, config::PrefixListRegistry<types::IPv6Prefix>>(config::PrefixListRegistry<types::IPv6Prefix>&);
