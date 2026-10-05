/**
 * TODO add doxy comment
 */

#ifndef SHOW_BUILDER_HPP
#define SHOW_BUILDER_HPP

#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "utils/TokenHash.hpp" // IWYU pragma: keep

namespace show
{
template <typename T>
using PropGetter = std::string (*)(T& ctx);

template <typename T>
using PropListGetter = std::vector<std::string> (*)(T& ctx);

template <typename T, typename R>
using PropParentGetter = R& (*)(T& ctx);

template <typename T, typename R>
using PropListParentGetter = std::vector<R*> (*)(T& ctx);

template <bool L>
using PropResult = std::conditional_t<L, std::vector<std::string>, std::string>;
inline void propPush(std::string& out, std::string v) { out = std::move(v); }
inline void propPush(std::vector<std::string>& out, std::string v) { out.push_back(std::move(v)); }

template <class T>
std::string propGet(PropGetter<T> f, T& c) { return f(c); }

template <class T>
std::vector<std::string> propGetList(PropListGetter<T> f, T& c) { return f(c); }

template <class T, class R>
R& propUp(PropParentGetter<T, R> f, T& c) { return f(c); }

template <class T, class R>
std::vector<R*> propUpList(PropListParentGetter<T, R> f, T& c) { return f(c); }

template <uint32_t> inline constexpr bool propUnknownKey = false;
}

#define SHOW_PP_EMPTY()
#define SHOW_PP_DEFER(id) id SHOW_PP_EMPTY()
#define SHOW_PP_EXPAND(...) __VA_ARGS__
#define SHOW_PP_APPLY(m, args) m args
#define SHOW_PP_APPLY_TOP(m, args) m args
#define SHOW_PP_CAT_(a, b) a##b
#define SHOW_PP_CAT(a, b) SHOW_PP_CAT_(a, b)
#define SHOW_PP_FIRST(a, ...) a

#define SHOW_PP_EVAL(...)  SHOW_PP_EVAL4(SHOW_PP_EVAL4(SHOW_PP_EVAL4(SHOW_PP_EVAL4(__VA_ARGS__))))
#define SHOW_PP_EVAL4(...) SHOW_PP_EVAL3(SHOW_PP_EVAL3(SHOW_PP_EVAL3(SHOW_PP_EVAL3(__VA_ARGS__))))
#define SHOW_PP_EVAL3(...) SHOW_PP_EVAL2(SHOW_PP_EVAL2(SHOW_PP_EVAL2(SHOW_PP_EVAL2(__VA_ARGS__))))
#define SHOW_PP_EVAL2(...) SHOW_PP_EVAL1(SHOW_PP_EVAL1(SHOW_PP_EVAL1(SHOW_PP_EVAL1(__VA_ARGS__))))
#define SHOW_PP_EVAL1(...) __VA_ARGS__

#define PROP(X, n, ...) \
    (X, SHOW_PP_FIRST(__VA_OPT__(1,) 0, ~), n __VA_OPT__(,) __VA_ARGS__)

#define PROP_LIST(X, n, ...) \
    (X, SHOW_PP_FIRST(__VA_OPT__(3,) 2, ~), n __VA_OPT__(,) __VA_ARGS__)

#define SHOW_MAP_I() SHOW_MAP
#define SHOW_MAP(p, first, ...) \
    PROP_WALK(p, first) \
    __VA_OPT__(SHOW_PP_DEFER(SHOW_MAP_I)()(p, __VA_ARGS__))

#define PROP_WALK(p, node) SHOW_PP_APPLY(PROP_WALK_I, (p, SHOW_PP_EXPAND node))

#define PROP_WALK_I(p, X, kind, n, ...) \
    SHOW_PP_CAT(PROP_WALK_K, kind)(p, X, n __VA_OPT__(,) __VA_ARGS__)

#define PROP_WALK_K0(p, X, n)        PROP_GEN_OR_ENT(X, 0)(p, n)
#define PROP_WALK_K2(p, X, n)        PROP_GEN_OR_ENT(X, 2)(p, n)
#define PROP_WALK_K1(p, X, n, T, ...) \
    PROP_GEN_OR_ENT(X, 1)(p, n, T) \
    __VA_OPT__(SHOW_PP_DEFER(SHOW_MAP_I)()(n, __VA_ARGS__))
#define PROP_WALK_K3(p, X, n, T, ...) \
    PROP_GEN_OR_ENT(X, 3)(p, n, T) \
    __VA_OPT__(SHOW_PP_DEFER(SHOW_MAP_I)()(n, __VA_ARGS__))

#define PROP_GEN_OR_ENT(X, kind) SHOW_PP_CAT(SHOW_PP_CAT(X, _), kind)

#define PROP_RUN_SCALAR(n, p) \
    inline auto run_##n(Root& r) \
    { return p##_up::collect(r, [](auto& c) { return propGet(get_##n, c); }); }

#define PROP_RUN_LIST(n, p) \
    inline auto run_##n(Root& r) \
    { return p##_up::collect(r, [](auto& c) { return propGetList(get_##n, c); }); }

#define PROP_UP_SCALAR(n, p) \
    struct n##_up \
    { \
        template <class F> static auto collect(Root& r, F&& f) \
        { return p##_up::collect(r, [&](auto& m) { return f(propUp(parent_##n, m)); }); } \
    };

#define PROP_UP_LIST(n, p) \
    struct n##_up \
    { \
        template <class F> static auto collect(Root& r, F&& f) \
        { \
            return p##_up::collect(r, [&](auto& m) { \
                std::vector<std::decay_t<decltype(f(std::declval<n##_ctx&>()))>> v; \
                for (auto* item : propUpList(parent_##n, m)) v.push_back(f(*item)); \
                return v; \
            }); \
        } \
    };

#define PROP_GEN_0(p, n) \
    std::string get_##n(p##_ctx&); \
    PROP_RUN_SCALAR(n, p)

#define PROP_GEN_1(p, n, T) \
    using n##_ctx = T; \
    std::string get_##n(p##_ctx&); \
    T& parent_##n(p##_ctx&); \
    PROP_RUN_SCALAR(n, p) \
    PROP_UP_SCALAR(n, p)

#define PROP_GEN_2(p, n) \
    std::vector<std::string> get_##n(p##_ctx&); \
    PROP_RUN_LIST(n, p)

#define PROP_GEN_3(p, n, T) \
    using n##_ctx = T; \
    std::vector<std::string> get_##n(p##_ctx&); \
    std::vector<T*> parent_##n(p##_ctx&); \
    PROP_RUN_LIST(n, p) \
    PROP_UP_LIST(n, p)

#define PROP_ENT_NODE(n) \
    template <> inline auto get<utils::tokenHash(#n)>(Root& r) { return run_##n(r); }

#define PROP_ENT_0(p, n) PROP_ENT_NODE(n)
#define PROP_ENT_1(p, n, T) PROP_ENT_NODE(n)
#define PROP_ENT_2(p, n) PROP_ENT_NODE(n)
#define PROP_ENT_3(p, n, T) PROP_ENT_NODE(n)

#define PROP_VISIT_CASE(n) \
    case utils::tokenHash(#n): visitor(get<utils::tokenHash(#n)>(root)); return true;

#define PROP_VISIT_0(p, n)      PROP_VISIT_CASE(n)
#define PROP_VISIT_1(p, n, T)   PROP_VISIT_CASE(n)
#define PROP_VISIT_2(p, n)      PROP_VISIT_CASE(n)
#define PROP_VISIT_3(p, n, T)   PROP_VISIT_CASE(n)

#define DEFINE_PROP_TREE(NAME, TREE, TYPE) \
    namespace NAME \
    { \
        using Root = TYPE; \
        using PROPROOT_ctx = TYPE; \
        struct PROPROOT_up \
        { template <class F> static auto collect(Root& r, F&& f) { return f(r); } }; \
        template <uint32_t H> \
        auto get(Root& root) { static_assert(propUnknownKey<H>, "unknown prop"); } \
        SHOW_PP_EVAL(SHOW_PP_APPLY_TOP(SHOW_MAP, (PROPROOT, TREE(PROP_GEN)))) \
        SHOW_PP_EVAL(SHOW_PP_APPLY_TOP(SHOW_MAP, (PROPROOT, TREE(PROP_ENT)))) \
        template <typename F> \
        bool visitProp(uint32_t tok, Root& root, F&& visitor) \
        { \
            switch (tok) \
            { SHOW_PP_EVAL(SHOW_PP_APPLY_TOP(SHOW_MAP, (PROPROOT, TREE(PROP_VISIT)))) } \
            return false; \
        } \
    } \

namespace show
{
template <typename T>
struct FnTraits;

template <typename R, typename T>
struct FnTraits<R(*)(T&)>
{
    using Return = R;
    using Ctx = T;
};
}

namespace show
{
struct User {};
struct Group {};

#define DEVICE_TREE(X)                                   \
    PROP(X, name),                                       \
    PROP(X, owner, User,                                 \
        PROP(X, email),                                  \
        PROP_LIST(X, groups, Group,                      \
            PROP(X, groupName))),                        \
    PROP_LIST(X, tags)

struct Buh {} b;
DEFINE_PROP_TREE(buh, DEVICE_TREE, Buh)
}

#define DEFINE_PROP_FETCHER(NAME, PROP, CTX) \
    using FnCtx = FnTraits<decltype(&NAME::get_##PROP)>; \
    FnCtx::Return NAME::get_##PROP(FnCtx::Ctx& CTX)

#define DEFINE_PARENT_FETCHER(NAME, PROP, CTX) \
    using FnCtx = FnTraits<decltype(&NAME::parent_##PROP)>; \
    FnCtx::Return NAME::parent_##PROP(FnCtx::Ctx& CTX)

#endif // SHOW_BUILDER_HPP
