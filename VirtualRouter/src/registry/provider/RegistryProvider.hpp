/**
 * @file RegistryProvider.hpp
 * @brief CRTP mixin giving a protocol class an owned Stat object, discoverable through its registry.
 */

#ifndef REGISTRY_PROVIDER_HPP
#define REGISTRY_PROVIDER_HPP

#include <type_traits>
#include <utility>

#include <registry/config/ConfigTraits.hpp>

namespace registry
{
// Was (removed: a stat replaced the prop tree a show used to render against -- see ShowBuilder.hpp):
// struct NoPropTree {};

/**
 * @class RegistryProvider
 * @brief Owns a `Stat` object on behalf of `Derived`, and registers `Derived*`
 * with `Registry` for the object's lifetime, so consumers can discover it
 * without going through `Derived`'s own type.
 *
 * `Derived` inherits from this (e.g. `class Eigrp : RegistryProvider<Eigrp,
 * EigrpRegistry, show::eigrp::Eigrp>`). The base owns `Stat`; it only holds a
 * reference to `Registry`, since the registry is not the one answering for the
 * stat's lifetime -- `Derived` is, same as everything else `Derived` owns.
 *
 * The stat is the whole of what a show can see: a `show::StatRoot` subclass
 * whose members are the values `Derived` chose to publish (see ShowBuilder.hpp),
 * reached generically as `D::Stat` rather than by naming the protocol's type at
 * each call site. A format (the compiled XML in commands.bin) names no C++
 * type at all, so this is a one-time-per-protocol binding, not a per-format one.
 *
 * @tparam Derived  The owning protocol class, passed to `static_cast` by CRTP.
 * @tparam Registry The config registry type `Derived` registers against.
 * @tparam Stat     The object this mixin constructs and owns; a `show::StatRoot`
 *                  subclass for a protocol that backs a show, and a placeholder
 *                  for one that does not yet.
 */
template <typename D, typename R, typename S>
class RegistryProvider
{
public:
    using Stat = S;
    // Was (removed with NoPropTree above; a show reaches the stat as D::Stat now):
    // using PropTree = Tree;

    template <typename... A>
    explicit RegistryProvider(R& reg, D* derived, A&&... statArgs)
        : c(reg), s(makeStat(reg, std::forward<A>(statArgs)...))
    {
        static_assert(config::IsConfigRegistryWrapper<R>, "NOOOO, THATS NOT A REGISTRY GOOBER!!");
        reg.context().set(derived);
    }

    RegistryProvider(const RegistryProvider&) = delete;
    RegistryProvider& operator=(const RegistryProvider&) = delete;

    S& stat() noexcept { return s; }
    const S& stat() const noexcept { return s; }

    R& configs() noexcept { return c; }
    const R& configs() const noexcept { return c; }

private:
    /// @brief Builds the stat from @p args when the protocol passed any, else with the registry when it takes one.
    template <typename... A>
    static S makeStat(R& registry, A&&... args)
    {
        if constexpr (sizeof...(A) > 0) return S(std::forward<A>(args)...);
        else if constexpr (std::is_constructible_v<S, R&>) return S{registry};
        else return S{};
    }

    R& c;
    S s;
};
}

#endif // REGISTRY_PROVIDER_HPP
