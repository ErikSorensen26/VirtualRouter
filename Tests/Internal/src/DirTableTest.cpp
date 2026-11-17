// DirTableTest.cpp

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <random>
#include <utility>
#include <vector>

#include <DirTable.hpp>

namespace {

// DirTable as a 24-8 and a 16-8-8 layout, for IPv4 and IPv6
using Table24 = DirTable<uint32_t, 24, 8>;
using Table16 = DirTable<uint32_t, 16, 8>;
using Table24v6 = DirTable<__uint128_t, 24, 8>;
using Table16v6 = DirTable<__uint128_t, 16, 8>;

template <typename A>
A maskOf(A a, uint8_t len)
{
    constexpr unsigned W = sizeof(A) * 8;
    if (len == 0) return 0;
    if (len >= W) return a;
    return a & (~A{0} << (W - len));
}

uint32_t ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return (uint32_t{a} << 24) | (uint32_t{b} << 16) | (uint32_t{c} << 8) | d;
}

// brute-force longest-prefix match used as the oracle
template <typename A>
struct Reference
{
    std::map<std::pair<uint8_t, A>, uint32_t> routes;

    void insert(A pfx, uint8_t len, uint32_t id) { routes[{len, maskOf<A>(pfx, len)}] = id; }
    bool erase(A pfx, uint8_t len) { return routes.erase({len, maskOf<A>(pfx, len)}) != 0; }

    uint32_t lookup(A a) const
    {
        for (int l = sizeof(A) * 8; l >= 0; --l)
        {
            auto it = routes.find({static_cast<uint8_t>(l), maskOf<A>(a, static_cast<uint8_t>(l))});
            if (it != routes.end()) return it->second;
        }
        return 0;
    }
};

template <typename T>
void emptyTable()
{
    T t;
    EXPECT_EQ(t.lookup(0), 0u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 0u);
    EXPECT_EQ(t.lookup(0xFFFFFFFFu), 0u);
}

template <typename T>
void defaultRoute()
{
    T t;
    EXPECT_TRUE(t.insert(0, 0, 7));
    EXPECT_EQ(t.lookup(0), 7u);
    EXPECT_EQ(t.lookup(ip(200, 1, 1, 1)), 7u);
    EXPECT_TRUE(t.erase(0, 0));
    EXPECT_EQ(t.lookup(ip(200, 1, 1, 1)), 0u);
    EXPECT_FALSE(t.erase(0, 0));
}

template <typename T>
void rejectsBadArguments()
{
    T t;
    EXPECT_FALSE(t.insert(0, 33, 1));
    EXPECT_FALSE(t.insert(ip(1, 0, 0, 0), 8, 0));
    EXPECT_FALSE(t.insert(ip(1, 0, 0, 0), 8, 0x80000000u));
    EXPECT_TRUE(t.insert(ip(1, 0, 0, 0), 8, T::MAX_ID));
    EXPECT_EQ(t.lookup(ip(1, 2, 3, 4)), T::MAX_ID);
}

template <typename T>
void exactLengths()
{
    // one route at every length that crosses a root or group boundary
    const uint8_t lens[] = {1, 7, 8, 15, 16, 17, 23, 24, 25, 31, 32};
    for (uint8_t len : lens)
    {
        T t;
        const uint32_t base = maskOf<uint32_t>(ip(172, 21, 99, 77), len);
        ASSERT_TRUE(t.insert(base, len, len)) << "len " << int(len);
        EXPECT_EQ(t.lookup(base), len) << "len " << int(len);
        const uint32_t last = len == 32 ? base : (base | (~uint32_t{0} >> len));
        EXPECT_EQ(t.lookup(last), len) << "last, len " << int(len);
        if (last != 0xFFFFFFFFu) EXPECT_EQ(t.lookup(last + 1), 0u) << "past end, len " << int(len);
        if (base != 0) EXPECT_EQ(t.lookup(base - 1), 0u) << "before start, len " << int(len);
    }
}

template <typename T>
void longestWins(bool shortFirst)
{
    T t;
    struct R { uint32_t p; uint8_t l; uint32_t id; };
    std::vector<R> rs = {{ip(10, 0, 0, 0), 8, 8}, {ip(10, 1, 0, 0), 16, 16}, {ip(10, 1, 2, 0), 24, 24},
                         {ip(10, 1, 2, 128), 25, 25}, {ip(10, 1, 2, 200), 32, 32}};
    if (!shortFirst) std::reverse(rs.begin(), rs.end());
    for (auto& r : rs) ASSERT_TRUE(t.insert(r.p, r.l, r.id));

    EXPECT_EQ(t.lookup(ip(10, 9, 9, 9)), 8u);
    EXPECT_EQ(t.lookup(ip(10, 1, 9, 9)), 16u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 5)), 24u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 127)), 24u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 128)), 25u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 199)), 25u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 200)), 32u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 201)), 25u);
    EXPECT_EQ(t.lookup(ip(11, 0, 0, 0)), 0u);
}

template <typename T>
void eraseRevealsCover()
{
    T t;
    t.insert(ip(10, 0, 0, 0), 8, 8);
    t.insert(ip(10, 1, 0, 0), 16, 16);
    t.insert(ip(10, 1, 2, 0), 24, 24);
    t.insert(ip(10, 1, 2, 3), 32, 32);

    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 32u);
    EXPECT_TRUE(t.erase(ip(10, 1, 2, 3), 32));
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 24u);
    EXPECT_TRUE(t.erase(ip(10, 1, 2, 0), 24));
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 16u);
    EXPECT_TRUE(t.erase(ip(10, 1, 0, 0), 16));
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 8u);
    EXPECT_TRUE(t.erase(ip(10, 0, 0, 0), 8));
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 0u);
}

template <typename T>
void eraseAbsent()
{
    T t;
    t.insert(ip(10, 1, 2, 0), 24, 5);
    EXPECT_FALSE(t.erase(ip(10, 1, 2, 0), 25));
    EXPECT_FALSE(t.erase(ip(10, 1, 3, 0), 24));
    EXPECT_FALSE(t.erase(ip(10, 1, 0, 0), 16));
    EXPECT_FALSE(t.erase(0, 33));
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 9)), 5u);
}

template <typename T>
void unmaskedPrefixAndReplace()
{
    // host bits below the prefix length behave like the masked prefix
    T t;
    t.insert(ip(10, 1, 2, 77), 20, 5);
    EXPECT_EQ(t.lookup(ip(10, 1, 0, 0)), 5u);
    EXPECT_EQ(t.lookup(ip(10, 1, 15, 255)), 5u);
    EXPECT_EQ(t.lookup(ip(10, 1, 16, 0)), 0u);

    t.insert(ip(10, 1, 0, 0), 20, 6);
    EXPECT_EQ(t.lookup(ip(10, 1, 3, 3)), 6u);

    EXPECT_TRUE(t.erase(ip(10, 1, 2, 200), 20));
    EXPECT_EQ(t.lookup(ip(10, 1, 3, 3)), 0u);
}

template <typename T>
void clearThenReuse()
{
    T t;
    t.insert(0, 0, 9);
    t.insert(ip(10, 0, 0, 0), 8, 1);
    t.insert(ip(10, 1, 2, 3), 32, 2);
    t.clear();
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 0u);
    EXPECT_EQ(t.lookup(ip(1, 1, 1, 1)), 0u);

    t.insert(ip(10, 1, 2, 3), 32, 3);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 3)), 3u);
    EXPECT_EQ(t.lookup(ip(10, 1, 2, 4)), 0u);
}

template <typename T, typename A>
void randomDifferential(uint32_t seed, int ops)
{
    T t;
    Reference<A> ref;
    std::mt19937_64 rng(seed);
    constexpr unsigned W = sizeof(A) * 8;

    auto rnd = [&]() { A b = 0; for (unsigned k = 0; k < W / 64; ++k) b = (b << 64) | rng(); return b; };

    // few bases so prefixes nest heavily
    std::vector<A> bases;
    for (int i = 0; i < 6; ++i) bases.push_back(rnd());

    std::vector<std::pair<A, uint8_t>> live;
    std::vector<A> probes;

    for (int i = 0; i < ops; ++i)
    {
        if (!live.empty() && rng() % 3 == 0)
        {
            const size_t k = rng() % live.size();
            auto [p, l] = live[k];
            ASSERT_TRUE(t.erase(p, l));
            ASSERT_TRUE(ref.erase(p, l));
            live.erase(live.begin() + static_cast<long>(k));
        }
        else
        {
            const uint32_t r = rng() % 10;
            const uint8_t len = r < 2 ? 8 : r < 4 ? 16 : r < 6 ? 24 : static_cast<uint8_t>(1 + rng() % W);
            const A p = maskOf<A>(bases[rng() % bases.size()] ^ (rnd() & A(0xFFFF)), len);
            const uint32_t id = 1 + static_cast<uint32_t>(rng() % 100000);
            ASSERT_TRUE(t.insert(p, len, id));
            ref.insert(p, len, id);
            if (std::find(live.begin(), live.end(), std::make_pair(p, len)) == live.end()) live.push_back({p, len});
            const A hostMask = len >= W ? A(0) : (~A(0) >> len);
            probes.push_back(p | (rnd() & hostMask));
        }

        if (i % 64 == 63)
        {
            std::vector<A> addrs;
            for (int j = 0; j < 300 && !probes.empty(); ++j) addrs.push_back(probes[rng() % probes.size()]);
            for (int j = 0; j < 60; ++j) addrs.push_back(bases[rng() % bases.size()] ^ (rnd() & A(0x1FFFF)));
            for (A a : addrs) ASSERT_EQ(t.lookup(a), ref.lookup(a));

            // sizes around the vector width and the scalar block size
            for (size_t n : {size_t(0), size_t(1), size_t(7), size_t(8), size_t(9), size_t(17), addrs.size()})
            {
                std::vector<uint32_t> out(n, 0xDEADBEEFu);
                t.lookupBulk(addrs.data(), out.data(), n);
                for (size_t j = 0; j < n; ++j) ASSERT_EQ(out[j], ref.lookup(addrs[j])) << "bulk n=" << n << " j=" << j;
            }
        }
    }

    // drain everything and the table must be empty again
    for (auto [p, l] : live)
    {
        ASSERT_TRUE(t.erase(p, l));
        ref.erase(p, l);
    }
    for (A a : probes) ASSERT_EQ(t.lookup(a), 0u);
}

template <typename T>
void groupArenaExhaustion()
{
    T t;
    ASSERT_TRUE(t.insert(ip(10, 0, 0, 0), 8, 1));

    // a /32 in every /24 forces at least one group per /24 until the arena runs out
    uint32_t made = 0;
    bool failed = false;
    for (uint32_t i = 0; i < (1u << 22) && !failed; ++i)
    {
        if (t.insert((i << 8) | 1, 32, 2 + (i & 0xFFFF))) ++made;
        else failed = true;
    }
    ASSERT_TRUE(failed);
    EXPECT_LE(made, T::MAX_GROUPS);
    EXPECT_EQ(t.lookup(ip(10, 0, 0, 0)), 1u);          // the existing route is untouched by the failed insert
    EXPECT_EQ(t.lookup((5u << 8) | 1), 2u + 5u);       // routes installed before the arena filled still resolve
}

} // namespace

#define DIR_ALL(name)                                              \
    TEST(DirTableTest, name##_DirTable_24_8) { name<Table24>(); }  \
    TEST(DirTableTest, name##_DirTable_16_8_8) { name<Table16>(); }

DIR_ALL(emptyTable)
DIR_ALL(defaultRoute)
DIR_ALL(rejectsBadArguments)
DIR_ALL(exactLengths)
DIR_ALL(eraseRevealsCover)
DIR_ALL(eraseAbsent)
DIR_ALL(unmaskedPrefixAndReplace)
DIR_ALL(clearThenReuse)
DIR_ALL(groupArenaExhaustion)

#define DIR_LONGEST(order, flag)                                                         \
    TEST(DirTableTest, longestWins##order##_DirTable_24_8) { longestWins<Table24>(flag); } \
    TEST(DirTableTest, longestWins##order##_DirTable_16_8_8) { longestWins<Table16>(flag); }

DIR_LONGEST(ShortFirst, true)
DIR_LONGEST(LongFirst, false)

TEST(DirTableTest, randomDifferential_DirTable_24_8)
{
    for (uint32_t seed = 1; seed <= 3; ++seed) randomDifferential<Table24, uint32_t>(seed, 1500);
}

TEST(DirTableTest, randomDifferential_DirTable_16_8_8)
{
    for (uint32_t seed = 1; seed <= 3; ++seed) randomDifferential<Table16, uint32_t>(seed, 1500);
}

TEST(DirTableTest, randomDifferentialIpv6_DirTable_24_8)
{
    for (uint32_t seed = 1; seed <= 2; ++seed) randomDifferential<Table24v6, __uint128_t>(seed, 800);
}

TEST(DirTableTest, randomDifferentialIpv6_DirTable_16_8_8)
{
    for (uint32_t seed = 1; seed <= 2; ++seed) randomDifferential<Table16v6, __uint128_t>(seed, 800);
}
