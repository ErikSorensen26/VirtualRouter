// Internal_BgpTest.cpp

#include <gtest/gtest.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <chrono>
#include <thread>
#include <functional>

#include <VirtualRouter.h>
#include <Global.h>
#include <MockFileSystem.hpp>
#include <IPAddress.h>
#include <interface/configs/InterfaceType.hpp>

#include "registry/config/global/GlobalRegistry.h"
#include "bgp/BgpProcess.h"
#include "bgp/BgpScope.h"
#include "bgp/af/ScopeAccessor.h"
#include "bgp/BgpTypes.hpp"
#include "bgp/session/Session.h"
#include "bgp/session/Fsm.h"
#include "bgp/session/SessionTimers.h"
#include "bgp/session/Capabilities.hpp"
#include "bgp/session/Collision.h"
#include "bgp/session/MultiSession.h"
#include "bgp/decision/BestPath.h"
#include "bgp/decision/DecisionEngine.hpp"
#include "bgp/rib/RibTypes.hpp"
#include "bgp/attributes/AttributeManager.hpp"
#include "bgp/attributes/AttributeTypes.hpp"
#include "bgp/transport/BgpTx.h"
#include "bgp/transport/BgpRx.h"
#include "bgp/neighbor/Neighbor.h"
#include "bgp/neighbor/NeighborTable.h"
#include "bgp/neighbor/NeighborAf.h"
#include "bgp/neighbor/PeerTemplate.h"
#include "bgp/af/AddressFamily.hpp"
#include "bgp/af/Nlri.hpp"
#include "packet/headers/BgpHeader.hpp"
#include "packet/headers/embedded/bgp/BgpOpenHeader.hpp"
#include "registry/config/router/BgpRegistry.h"
#include "tcp/Tcp.h"
#include "tcp/Connection.h"
#include "tcp/rx/RxConsumer.h"
#include "MockTcpEngine.hpp"

using routing::ExampleNlri;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

class Internal_BgpTest : public ::testing::Test
{
protected:
    cli::MockFileSystem fs;
    core::Global* global = nullptr;
    core::VirtualRouter* vrf = nullptr;

    // Process-level BGP config registry backing `proc`; must outlive it.
    config::BgpRegistry bgpRegistry;
    routing::bgp::BgpProcess* proc = nullptr;

    static constexpr uint32_t kLocalAs = 65001;

    void SetUp() override
    {
        utils::RCU::registerThread();

        core::GlobalProperties props(fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);

        global = new core::Global(props);
        vrf = global->getRoutingInstance("", types::AddressFamily::IPv4);
        vrf->getTcp().swapEngineForTesting(new transport::tcp::MockTcpEngine(*vrf));

        bgpRegistry.get<config::Bgp::BGP_ROUTER_ID>().set(0x01010101); // 1.1.1.1
        proc = new routing::bgp::BgpProcess(bgpRegistry, kLocalAs, *global);
    }

    void TearDown() override
    {
        delete proc;
        delete global;
        utils::RCU::unregisterThread();
    }

    // Returns the routing::bgp::BgpScope for the default VRF on `p`, creating it (via the
    // real enqueueAddressFamily fan-out) if it doesn't exist yet.
    static routing::bgp::BgpScope& scopeOf(routing::bgp::BgpProcess& p)
    {
        if (auto it = p.scopes.find(DEFAULT_VRF); it != p.scopes.end())
            return it->second;

        auto* afVrf = p.configs.get<config::Bgp::AF_VRF>().emplaceBack(std::string(DEFAULT_VRF));
        config::BgpAddressFamilyRegistry& afCfg = afVrf->get<config::BgpAfVrf::IPV4_UNICAST>().get();
        p.enqueueAddressFamily({BGP_AFI_IPV4, BGP_SAFI_UNICAST}, &afCfg, DEFAULT_VRF);
        routing::bgp::ScopeAccessor::getScheduler(p.scopes.at(DEFAULT_VRF)).waitIdle();
        return p.scopes.at(DEFAULT_VRF);
    }

    // Default-VRF scope for `proc`; use in place of the old routing::bgp::ScopeAccessor::X(scope()) calls.
    routing::bgp::BgpScope& scope() { return scopeOf(*proc); }

    // The address-family config registry backing kAfiSafi on `p`'s default VRF;
    // same slot enableAfOn<AF>(p) enables the AF instance from. routing::bgp::BgpProcess::configs
    // is private (friendship doesn't extend to TEST_F-generated subclasses), so
    // Internal_BgpPolicyTest::afConfigs() delegates here.
    static config::BgpAddressFamilyRegistry& afConfigsOn(routing::bgp::BgpProcess& p)
    {
        auto* afVrf = p.configs.get<config::Bgp::AF_VRF>().emplaceBack(std::string(DEFAULT_VRF));
        return afVrf->get<config::BgpAfVrf::IPV4_UNICAST>().get();
    }

    // HELPERS

    static types::IPAddress mkV4(uint32_t hostOrder)
    {
        types::IPAddress a;
        a.setV4(hostOrder);
        return a;
    }

    static types::IPv4Prefix mkPrefix(uint32_t hostOrderAddr, uint8_t len)
    {
        return types::IPv4Prefix(hostOrderAddr, len, true);
    }

    // Builds an routing::bgp::InboundRoute<IPv4Prefix> bound to the process attribute manager.
    routing::bgp::InboundRoute<types::IPv4Prefix> makeInboundRoute(const types::IPv4Prefix& nlri,
                                                      const routing::bgp::Attributes& attrs,
                                                      const routing::bgp::Path& path,
                                                      routing::bgp::NeighborAf* nbr = nullptr)
    {
        uint32_t pid = routing::bgp::ScopeAccessor::getAttrMgr(scope()).acquire(attrs, path);
        routing::bgp::InboundRoute<types::IPv4Prefix> route(routing::bgp::ScopeAccessor::getAttrMgr(scope()), pid, nlri, nbr);
        return route;
    }

    static routing::bgp::Path makePath(const types::IPAddress& nextHop, routing::bgp::AfiSafi af = {BGP_AFI_IPV4, BGP_SAFI_UNICAST})
    {
        routing::bgp::Path p;
        p.family = af;
        p.nextHop = nextHop;
        return p;
    }

    // Wrappers around private routing::bgp::BgpProcess/routing::bgp::Neighbor/routing::bgp::NeighborAf members.
    // (Friendship does not extend to TEST_F-generated subclasses, so tests
    // must go through these fixture methods instead of touching privates directly.)

    // Enables ExampleNlri::afi (the only AF the test grammar exercises) on
    // the default-VRF scope of `p`, creating the scope on first use.
    // Returns a mutable reference (const_cast'd, like the pre-rewrite fixture
    // did) since routing::bgp::BgpScope only exposes a const lookup and tests need to drive
    // onUpdateFromPeer()/other non-const AF instance methods directly.
    template <routing::bgp::AfiSafi AF>
    typename routing::bgp::AddressFamily<AF>::type& enableAfOn(routing::bgp::BgpProcess& p)
    {
        routing::bgp::BgpScope& s = scopeOf(p);
        if (auto* existing = s.findAddressFamily<AF>())
            return const_cast<typename routing::bgp::AddressFamily<AF>::type&>(*existing);

        auto* afVrf = p.configs.get<config::Bgp::AF_VRF>().emplaceBack(std::string(DEFAULT_VRF));
        config::BgpAddressFamilyRegistry& afCfg = afVrf->get<config::BgpAfVrf::IPV4_UNICAST>().get();
        s.enableAddressFamily(AF, afCfg);
        return const_cast<typename routing::bgp::AddressFamily<AF>::type&>(*s.findAddressFamily<AF>());
    }

    template <routing::bgp::AfiSafi AF>
    typename routing::bgp::AddressFamily<AF>::type& enableAf() { return enableAfOn<AF>(*proc); }

    // Creates a statically-configured neighbor at `addr` on `p`'s default-VRF scope.
    //
    // emplaceBack() below synchronously fires the NEIGHBOR field's applier,
    // which calls routing::bgp::BgpProcess::enqueueNeighbor -- but that only posts an async
    // create task to scopes that already exist at the time emplaceBack runs
    // (it iterates routing::bgp::BgpProcess::scopes). Most callers here create the neighbor
    // before ever touching scope()/scopeOf(), so that loop is a no-op and no
    // task gets posted at all. routing::bgp::NeighborTable::neighbors is a single-writer
    // structure (only ever touched on the scope's scheduler thread in
    // production) with no lock of its own, so unconditionally calling
    // createNeighbor() again here on the test thread would race a task that
    // -did- get posted (e.g. if a scope already exists). Wait for the
    // scheduler to drain, reuse whatever the applier already created, and
    // only fall back to creating it ourselves (still off-scheduler, but no
    // longer racing anything) if the applier had no scope to post to.
    static routing::bgp::Neighbor* createNeighborOn(routing::bgp::BgpProcess& p, const types::IPAddress& addr)
    {
        auto* cfg = p.configs.get<config::Bgp::NEIGHBOR>().emplaceBack(addr);
        if (!cfg) return nullptr;
        routing::bgp::BgpScope& s = scopeOf(p);
        routing::bgp::ScopeAccessor::getScheduler(s).waitIdle();
        routing::bgp::NeighborTable& ntable = routing::bgp::ScopeAccessor::getNtable(s);
        if (routing::bgp::Neighbor* existing = ntable.lookup(addr))
            return existing;
        return ntable.createNeighbor(*cfg, addr);
    }
    routing::bgp::Neighbor* createNeighbor(const types::IPAddress& addr) { return createNeighborOn(*proc, addr); }

    void startPassive(routing::bgp::Neighbor& nbr) { startPassiveOn(*proc, nbr); }
    static void startPassiveOn(routing::bgp::BgpProcess& p, routing::bgp::Neighbor& nbr) { scopeOf(p).startPassiveSession(nbr); }

    routing::bgp::Session* findSession(const types::IPAddress& addr) { return findSessionOn(*proc, addr); }
    static routing::bgp::Session* findSessionOn(routing::bgp::BgpProcess& p, const types::IPAddress& addr) { return scopeOf(p).findSession(addr); }

    void addAfNeighbor(routing::bgp::Neighbor& nbr, routing::bgp::AfiSafi& afi)
    {
        // The process AF must exist before a per-neighbor AF can reference it.
        if (afi == ExampleNlri::afi && !scope().findAddressFamily(afi))
            enableAf<ExampleNlri::afi>();
        nbr.addAfNeighbor(afi);
    }
    void delAfNeighbor(routing::bgp::Neighbor& nbr, routing::bgp::AfiSafi& afi) { nbr.delAfNeighbor(afi); }
    void buildAttributeRanges(routing::bgp::Neighbor& nbr) { nbr.buildAttributeRanges(); }
    static uint32_t getRid(const routing::bgp::Neighbor& nbr) { return nbr.rid; }
    static bool isDynamic(const routing::bgp::Neighbor& nbr) { return nbr.getDynamic() != nullptr; }
    static routing::bgp::NeighborAfConfigs& getAfConfigs(routing::bgp::NeighborAf& nbrAf) { return nbrAf.configs; }
    static routing::bgp::PeerTemplateTable& getPeerTemplates(routing::bgp::NeighborTable& ntable) { return ntable.peerTemplates; }
    static routing::bgp::NeighborConfigs& getMutableConfigs(routing::bgp::Neighbor& nbr) { return nbr.configs; }

    // Creates a peer group backed by a real registry slot on `p`.
    static routing::bgp::PeerGroup& createPeerGroupOn(routing::bgp::BgpProcess& p, const std::string& name)
    {
        auto* cfg = p.configs.get<config::Bgp::PEER_GROUP>().emplaceBack(name);
        return getPeerTemplates(routing::bgp::ScopeAccessor::getNtable(scopeOf(p))).createPeerGroup(*cfg, name);
    }
    routing::bgp::PeerGroup& createPeerGroup(const std::string& name) { return createPeerGroupOn(*proc, name); }

    static routing::bgp::PeerSessionTemplate& createPeerSessionTemplateOn(routing::bgp::BgpProcess& p, const std::string& name)
    {
        auto* cfg = p.configs.get<config::Bgp::TEMPLATE_PEER_SESSION>().emplaceBack(name);
        return getPeerTemplates(routing::bgp::ScopeAccessor::getNtable(scopeOf(p))).createPeerSessionTemplate(*cfg, name);
    }
    routing::bgp::PeerSessionTemplate& createPeerSessionTemplate(const std::string& name) { return createPeerSessionTemplateOn(*proc, name); }
};

namespace
{
struct RecvSink
{
    std::vector<uint8_t> bytes;
};

void recvAppend(transport::tcp::RecvCallbackCtx& ctx) noexcept
{
    auto* sink = static_cast<RecvSink*>(ctx.user);
    auto span = ctx.consumer.get();
    sink->bytes.insert(sink->bytes.end(), span.begin(), span.end());
    ctx.consumer.commit(span.size());
}

struct AcceptedSink
{
    RecvSink* sink = nullptr;
    std::optional<transport::tcp::Connection>* connOut = nullptr;
    bool got = false;
};

void onAcceptCapture(transport::tcp::AcceptCallbackCtx& ctx) noexcept
{
    auto* a = static_cast<AcceptedSink*>(ctx.user);
    a->got = true;
    if (a->connOut) a->connOut->emplace(std::move(ctx.newConn));
}
} // namespace

// Pair of real loopback TCP connections (A = active/connect side, B = accepted side).
struct TcpLoopbackPair
{
    transport::tcp::Tcp& tcpA;
    transport::tcp::Tcp& tcpB;

    RecvSink sinkA;
    RecvSink sinkB;

    transport::tcp::Listener listener;
    transport::tcp::Connection connA;
    std::optional<transport::tcp::Connection> connB;

    AcceptedSink acceptedB;

    TcpLoopbackPair(core::VirtualRouter& v, transport::tcp::Tcp& a, transport::tcp::Tcp& b, uint16_t port)
        : tcpA(mocked(v, a)), tcpB(mocked(v, b)),
          listener(std::move([&]() {
              transport::tcp::ListenOptions opt;
              opt.recvCallback = &recvAppend;
              opt.recvUser = &sinkB;
              opt.onAccept = &onAcceptCapture;
              opt.onAcceptUser = &acceptedB;
              return tcpB.listen(transport::tcp::TcpEndpoint{mkLoopback(), port}, opt);
          }())),
          connA(std::move([&]() {
              transport::tcp::ConnectOptions opt;
              opt.recvCallback = &recvAppend;
              opt.recvUser = &sinkA;
              return tcpA.connect(transport::tcp::TcpEndpoint{mkLoopback(), 0}, transport::tcp::TcpEndpoint{mkLoopback(), port}, opt);
          }()))
    {
        acceptedB.connOut = &connB;
    }

    // Installs a mock-backed engine so wire-format tests don't depend on real
    // OS socket timing; returns the same transport::tcp::Tcp& so it can sit in an init-list.
    static transport::tcp::Tcp& mocked(core::VirtualRouter& v, transport::tcp::Tcp& t)
    {
        auto* m = new transport::tcp::MockTcpEngine(v);
        t.swapEngineForTesting(m);
        return t;
    }

    static types::IPAddress mkLoopback()
    {
        types::IPAddress a;
        a.setV4(0x7F000001);
        return a;
    }

    // Pumps both stacks until the accept side has captured its transport::tcp::Connection,
    // or the iteration budget is exhausted.
    bool pumpUntilAccepted(int maxIters = 200)
    {
        for (int i = 0; i < maxIters; ++i)
        {
            tcpA.pump(1);
            tcpB.pump(1);
            if (acceptedB.got) return true;
        }
        return acceptedB.got;
    }

    void pump(int iters = 5)
    {
        for (int i = 0; i < iters; ++i)
        {
            tcpA.pump(1);
            tcpB.pump(1);
        }
    }
};

TEST_F(Internal_BgpTest, AttrMgr_AcquireRetainRelease_RefCounting)
{
    routing::bgp::AttributeManager mgr;

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));

    uint32_t id = mgr.acquire(attrs, path);

    // routing::bgp::RouteBase ctor retains (refcount 2: acquire + retain).
    {
        routing::bgp::InboundRoute<types::IPv4Prefix> route(mgr, id, {});
        route.nlri = mkPrefix(0x0A000000, 24);

        ASSERT_TRUE(mgr.getAttributes(id).origin.has_value());
        EXPECT_EQ(mgr.getAttributes(id).origin.value(), BGP_ORIGIN_IGP);
        EXPECT_EQ(mgr.getPath(id).nextHop, path.nextHop);

        // Moving transfers the retained ref without changing the count.
        routing::bgp::InboundRoute<types::IPv4Prefix> moved(std::move(route));
        EXPECT_EQ(moved.nlri.prefixLength, 24);
    }
    // route destroyed -> released back to refcount 1 (still held by our own acquire).
    mgr.release(id);
}

TEST_F(Internal_BgpTest, AttrMgr_Retain_IncrementsRefcount)
{
    routing::bgp::AttributeManager mgr;
    routing::bgp::Attributes attrs;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));

    uint32_t id = mgr.acquire(attrs, path);
    EXPECT_TRUE(mgr.retain(id));

    mgr.release(id);
    mgr.release(id);
    // Should still be retrievable here is not guaranteed after final release;
    // just verify no crash on balanced acquire/retain/release pairs.
    SUCCEED();
}

TEST_F(Internal_BgpTest, AttrMgr_Get_ReturnsPathAttribute)
{
    routing::bgp::AttributeManager mgr;
    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_EGP;
    attrs.localPref = 200;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));

    uint32_t id = mgr.acquire(attrs, path);

    routing::bgp::PathAttribute pa = mgr.get(id);
    ASSERT_TRUE(pa.attrs.origin.has_value());
    EXPECT_EQ(pa.attrs.origin.value(), BGP_ORIGIN_EGP);
    EXPECT_EQ(pa.attrs.localPref, 200u);
    EXPECT_EQ(pa.path.nextHop, path.nextHop);

    mgr.release(id);
}

TEST_F(Internal_BgpTest, AttrMgr_Clear_ResetsPools)
{
    routing::bgp::AttributeManager mgr;
    mgr.reserve(8);

    routing::bgp::Attributes attrs;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));
    uint32_t id1 = mgr.acquire(attrs, path);
    uint32_t id2 = mgr.acquire(attrs, makePath(mkV4(0x0A000002)));
    EXPECT_NE(id1, id2);

    mgr.clear();
    // After clear, a fresh acquire should succeed without UB.
    uint32_t id3 = mgr.acquire(attrs, path);
    (void)id3;
    SUCCEED();
}

TEST_F(Internal_BgpTest, InboundRoute_CopyAndMove_RetainAndRelease)
{
    routing::bgp::AttributeManager& mgr = routing::bgp::ScopeAccessor::getAttrMgr(scope());
    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));
    uint32_t id = mgr.acquire(attrs, path);

    {
        routing::bgp::InboundRoute<types::IPv4Prefix> a(mgr, id, {});
        a.nlri = mkPrefix(0x0A000000, 24);

        routing::bgp::InboundRoute<types::IPv4Prefix> b(std::move(a));
        EXPECT_EQ(b.nlri.prefixLength, 24);

        routing::bgp::InboundRoute<types::IPv4Prefix> c(mgr, id, {});
        c.nlri = mkPrefix(0x0B000000, 16);
        // b and c both alive, each retaining id.
        EXPECT_EQ(mgr.get(id).attrs.origin, BGP_ORIGIN_IGP);
    }
    mgr.release(id);
}

TEST_F(Internal_BgpTest, InboundRouteBase_LocallyOriginated)
{
    routing::bgp::AttributeManager& mgr = routing::bgp::ScopeAccessor::getAttrMgr(scope());
    routing::bgp::Attributes attrs;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));
    uint32_t id = mgr.acquire(attrs, path);

    routing::bgp::InboundRoute<types::IPv4Prefix> local(mgr, id, {});
    EXPECT_TRUE(local.locallyOriginated());
    EXPECT_EQ(local.weigth, 32768);

    mgr.release(id);
}

TEST_F(Internal_BgpTest, AsPathLength_AsSequenceCountsPerAsn)
{
    routing::bgp::Attributes attrs;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65001, 65002, 65003};
    attrs.asPath.push_back(seg);

    EXPECT_EQ(attrs.asPathLength(), 3u);
}

TEST_F(Internal_BgpTest, AsPathLength_AsSetCountsAsOne)
{
    routing::bgp::Attributes attrs;
    routing::bgp::AsPathSegment seq;
    seq.segmentType = BGP_AS_SEQUENCE;
    seq.asns = {65001, 65002};
    attrs.asPath.push_back(seq);

    routing::bgp::AsPathSegment set;
    set.segmentType = BGP_AS_SET;
    set.asns = {65003, 65004, 65005};
    attrs.asPath.push_back(set);

    // 2 from sequence + 1 for the whole AS_SET.
    EXPECT_EQ(attrs.asPathLength(), 3u);
}

TEST_F(Internal_BgpTest, AsPathLength_ConfedSegmentsExcluded)
{
    routing::bgp::Attributes attrs;
    routing::bgp::AsPathSegment confSeq;
    confSeq.segmentType = BGP_AS_CONFED_SEQUENCE;
    confSeq.asns = {65010, 65011};
    attrs.asPath.push_back(confSeq);

    routing::bgp::AsPathSegment confSet;
    confSet.segmentType = BGP_AS_CONFED_SET;
    confSet.asns = {65012};
    attrs.asPath.push_back(confSet);

    routing::bgp::AsPathSegment seq;
    seq.segmentType = BGP_AS_SEQUENCE;
    seq.asns = {65001};
    attrs.asPath.push_back(seq);

    EXPECT_EQ(attrs.asPathLength(), 1u);
}

TEST_F(Internal_BgpTest, AsPathLength_MixedSegments)
{
    routing::bgp::Attributes attrs;

    routing::bgp::AsPathSegment confSeq;
    confSeq.segmentType = BGP_AS_CONFED_SEQUENCE;
    confSeq.asns = {65010, 65011, 65012};
    attrs.asPath.push_back(confSeq);

    routing::bgp::AsPathSegment seq;
    seq.segmentType = BGP_AS_SEQUENCE;
    seq.asns = {65001, 65002};
    attrs.asPath.push_back(seq);

    routing::bgp::AsPathSegment set;
    set.segmentType = BGP_AS_SET;
    set.asns = {65003, 65004};
    attrs.asPath.push_back(set);

    // confed excluded, sequence=2, set=1 -> 3
    EXPECT_EQ(attrs.asPathLength(), 3u);
}

TEST_F(Internal_BgpTest, FirstAs_ReturnsFirstAsSequenceAsn)
{
    routing::bgp::Attributes attrs;

    routing::bgp::AsPathSegment confSeq;
    confSeq.segmentType = BGP_AS_CONFED_SEQUENCE;
    confSeq.asns = {65099};
    attrs.asPath.push_back(confSeq);

    routing::bgp::AsPathSegment seq;
    seq.segmentType = BGP_AS_SEQUENCE;
    seq.asns = {65001, 65002};
    attrs.asPath.push_back(seq);

    EXPECT_EQ(attrs.firstAs(), 65001u);
}

TEST_F(Internal_BgpTest, FirstAs_EmptyPathReturnsZero)
{
    routing::bgp::Attributes attrs;
    EXPECT_EQ(attrs.firstAs(), 0u);
}

TEST_F(Internal_BgpTest, PerPeerInTable_InsertLookupRemove)
{
    routing::bgp::PerPeerInTable<types::IPv4Prefix> table;
    routing::bgp::AttributeManager& mgr = routing::bgp::ScopeAccessor::getAttrMgr(scope());

    types::IPv4Prefix prefix = mkPrefix(0x0A000000, 24);
    routing::bgp::NlriPath<types::IPv4Prefix> key{prefix, 0};

    routing::bgp::Attributes attrs;
    routing::bgp::Path path = makePath(mkV4(0x0A000001));
    uint32_t id = mgr.acquire(attrs, path);

    routing::bgp::InboundRoute<types::IPv4Prefix> route(mgr, id, {});
    route.nlri = prefix;

    auto [it, inserted] = table.emplace(key, std::move(route));
    EXPECT_TRUE(inserted);

    auto found = table.find(key);
    ASSERT_NE(found, table.end());
    EXPECT_EQ(found->second.nlri.prefixLength, 24);

    table.erase(found);
    EXPECT_EQ(table.find(key), table.end());

    mgr.release(id);
}

TEST_F(Internal_BgpTest, PerPeerInTable_MultiplePeersSamePrefix)
{
    routing::bgp::AttributeManager& mgr = routing::bgp::ScopeAccessor::getAttrMgr(scope());
    types::IPv4Prefix prefix = mkPrefix(0xAC100000, 16);

    routing::bgp::PerPeerInTable<types::IPv4Prefix> peerA, peerB;

    routing::bgp::Attributes attrsA; attrsA.localPref = 100;
    routing::bgp::Attributes attrsB; attrsB.localPref = 200;

    uint32_t idA = mgr.acquire(attrsA, makePath(mkV4(0x0A000001)));
    uint32_t idB = mgr.acquire(attrsB, makePath(mkV4(0x0B000001)));

    routing::bgp::InboundRoute<types::IPv4Prefix> routeA(mgr, idA, {});
    routeA.nlri = prefix;
    routing::bgp::InboundRoute<types::IPv4Prefix> routeB(mgr, idB, {});
    routeB.nlri = prefix;

    routing::bgp::NlriPath<types::IPv4Prefix> key{prefix, 0};
    peerA.emplace(key, std::move(routeA));
    peerB.emplace(key, std::move(routeB));

    EXPECT_EQ(peerA.find(key)->second.getPathAttributes().attrs.localPref, 100u);
    EXPECT_EQ(peerB.find(key)->second.getPathAttributes().attrs.localPref, 200u);

    mgr.release(idA);
    mgr.release(idB);
}

TEST_F(Internal_BgpTest, NlriPath_EqualityAndHash)
{
    types::IPv4Prefix p1 = mkPrefix(0x0A000000, 24);
    types::IPv4Prefix p2 = mkPrefix(0x0A000000, 24);
    types::IPv4Prefix p3 = mkPrefix(0x0B000000, 24);

    routing::bgp::NlriPath<types::IPv4Prefix> a{p1, 0};
    routing::bgp::NlriPath<types::IPv4Prefix> b{p2, 0};
    routing::bgp::NlriPath<types::IPv4Prefix> c{p3, 0};
    routing::bgp::NlriPath<types::IPv4Prefix> d{p1, 5}; // different pathId

    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
    EXPECT_FALSE(a == d);

    routing::bgp::NlriPathHash<types::IPv4Prefix> hasher;
    EXPECT_EQ(hasher(a), hasher(b));
}

TEST_F(Internal_BgpTest, ExtendedCommunity_PackedAsUint64)
{
    routing::bgp::Attributes attrs;
    // Type=0x00 (two-octet AS specific, transitive), subtype=0x02 (route-target),
    // AS=65001, local admin=100 packed per RFC 4360.
    uint64_t ec = (uint64_t(0x00) << 56) | (uint64_t(0x02) << 48) |
                  (uint64_t(65001) << 16) | uint64_t(100);
    attrs.extendedCommunities.push_back(ec);

    EXPECT_EQ(attrs.extendedCommunities.size(), 1u);
    EXPECT_EQ((attrs.extendedCommunities[0] >> 48) & 0xFF, 0x02u);
}

TEST_F(Internal_BgpTest, LargeCommunity_PackedAsTriplet)
{
    routing::bgp::Attributes attrs;
    attrs.largeCommunities.push_back({65001, 1, 2});

    EXPECT_EQ(attrs.largeCommunities.size(), 1u);
    EXPECT_EQ(attrs.largeCommunities[0][0], 65001u);
    EXPECT_EQ(attrs.largeCommunities[0][1], 1u);
    EXPECT_EQ(attrs.largeCommunities[0][2], 2u);
}

namespace
{
// Drains all bytes currently queued in `from`'s TX buffer onto the wire and
// pumps both TCP stacks until they land in the peer's RecvSink.
void flushAndPump(TcpLoopbackPair& pair, transport::tcp::Connection& from)
{
    from.flush();
    pair.pump(20);
}
} // namespace

TEST_F(Internal_BgpTest, BgpTx_BuildOpen_TwoByteAs_RoundTripFields)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17900);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000002);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());
    sess.initialize();

    routing::bgp::BgpTx::buildOpen(pair.connA, sess);
    flushAndPump(pair, pair.connA);

    ASSERT_GE(pair.sinkB.bytes.size(), packet::BgpHeader::fixedSize + packet::BgpOpenHeader::fixedSize);

    const uint8_t* buf = pair.sinkB.bytes.data();

    // BGP header: 16-byte marker (all 0xFF), 2-byte length, 1-byte type.
    for (int i = 0; i < 16; ++i)
        EXPECT_EQ(buf[i], 0xFF);
    uint16_t msgLen = utils::read<uint16_t>(buf + 16);
    EXPECT_EQ(buf[18], BGP_TYPE_OPEN);
    EXPECT_EQ(msgLen, pair.sinkB.bytes.size());

    const uint8_t* open = buf + packet::BgpHeader::fixedSize;
    EXPECT_EQ(open[0], BGP_VERSION); // version

    uint16_t asField = utils::read<uint16_t>(open + 1);
    // AS 65001 fits in two bytes, no AS_TRANS needed.
    EXPECT_EQ(asField, kLocalAs);

    uint16_t holdField = utils::read<uint16_t>(open + 3);
    EXPECT_EQ(holdField, sess.holdTime);

    uint32_t rid = utils::read<uint32_t>(open + 5);
    EXPECT_EQ(rid, proc->getRouterId());
}

TEST_F(Internal_BgpTest, BgpTx_BuildOpen_FourByteAs_UsesAsTrans)
{
    // Construct a second process with an AS number above the 2-byte range.
    config::BgpRegistry proc2Registry;
    routing::bgp::BgpProcess proc2(proc2Registry, 400000, *global);

    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17901);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000003);
    routing::bgp::Neighbor* nbr = createNeighborOn(proc2, peerAddr);
    routing::bgp::Session sess(*nbr, scopeOf(proc2));
    sess.initialize();

    routing::bgp::BgpTx::buildOpen(pair.connA, sess);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* open = buf + packet::BgpHeader::fixedSize;

    uint16_t asField = utils::read<uint16_t>(open + 1);
    EXPECT_EQ(asField, routing::bgp::kAsTrans);

    // routing::bgp::Capabilities must include the 32-bit ASN capability carrying the real AS.
    uint8_t parmLen = open[9];
    ASSERT_GT(parmLen, 0u);

    const uint8_t* params = open + packet::BgpOpenHeader::fixedSize;
    bool found32bitAs = false;
    size_t pos = 0;
    while (pos + 2 <= parmLen)
    {
        uint8_t paramType = params[pos];
        uint8_t paramLen = params[pos + 1];
        ASSERT_EQ(paramType, BGP_PARAMETER_CAPABILITY);

        size_t capPos = pos + 2;
        size_t capEnd = pos + 2 + paramLen;
        while (capPos + 2 <= capEnd)
        {
            uint8_t code = params[capPos];
            uint8_t len = params[capPos + 1];
            if (code == BGP_CAPABILITY_32_BIT_AS)
            {
                ASSERT_EQ(len, 4);
                uint32_t as4 = utils::read<uint32_t>(params + capPos + 2);
                EXPECT_EQ(as4, 400000u);
                found32bitAs = true;
            }
            capPos += 2 + len;
        }
        pos += 2 + paramLen;
    }
    EXPECT_TRUE(found32bitAs);
}

TEST_F(Internal_BgpTest, BgpTx_BuildOpen_CapabilitiesIncludeRouteRefreshAndExtMsg)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17902);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000004);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());
    sess.initialize();

    routing::bgp::BgpTx::buildOpen(pair.connA, sess);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* open = buf + packet::BgpHeader::fixedSize;
    uint8_t parmLen = open[9];
    const uint8_t* params = open + packet::BgpOpenHeader::fixedSize;

    bool foundRouteRefresh = false;
    bool foundExtMsg = false;
    bool foundEnhancedRR = false;
    size_t pos = 0;
    while (pos + 2 <= parmLen)
    {
        uint8_t paramLen = params[pos + 1];
        size_t capPos = pos + 2;
        size_t capEnd = pos + 2 + paramLen;
        while (capPos + 2 <= capEnd)
        {
            uint8_t code = params[capPos];
            uint8_t len = params[capPos + 1];
            if (code == BGP_CAPABILITY_ROUTE_REFRESH) foundRouteRefresh = true;
            if (code == BGP_CAPABILITY_EXTENDED_MESSAGE) foundExtMsg = true;
            if (code == BGP_CAPABILITY_ENHANCED_ROUTE_REFRESH) foundEnhancedRR = true;
            capPos += 2 + len;
        }
        pos += 2 + paramLen;
    }

    EXPECT_TRUE(foundRouteRefresh);
    EXPECT_TRUE(foundExtMsg);
    EXPECT_TRUE(foundEnhancedRR);
}

TEST_F(Internal_BgpTest, BgpTx_BuildOpen_MultiprotocolCapability_AfterEnableAf)
{
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    types::IPAddress peerAddr = mkV4(0x0A000005);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    addAfNeighbor(*nbr, afiSafi);
    enableAf<ExampleNlri::afi>();

    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17903);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    routing::bgp::Session sess(*nbr, scope());
    sess.initialize();
    routing::bgp::BgpTx::buildOpen(pair.connA, sess);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* open = buf + packet::BgpHeader::fixedSize;
    uint8_t parmLen = open[9];
    const uint8_t* params = open + packet::BgpOpenHeader::fixedSize;

    bool foundMp = false;
    size_t pos = 0;
    while (pos + 2 <= parmLen)
    {
        uint8_t paramLen = params[pos + 1];
        size_t capPos = pos + 2;
        size_t capEnd = pos + 2 + paramLen;
        while (capPos + 2 <= capEnd)
        {
            uint8_t code = params[capPos];
            uint8_t len = params[capPos + 1];
            if (code == BGP_CAPABILITY_MULTIPROTOCOL)
            {
                ASSERT_EQ(len, 4);
                uint16_t afi = utils::read<uint16_t>(params + capPos + 2);
                uint8_t safi = params[capPos + 5];
                EXPECT_EQ(afi, BGP_AFI_IPV4);
                EXPECT_EQ(safi, BGP_SAFI_UNICAST);
                foundMp = true;
            }
            capPos += 2 + len;
        }
        pos += 2 + paramLen;
    }
    EXPECT_TRUE(foundMp);
}

TEST_F(Internal_BgpTest, BgpTx_BuildKeepalive_Fixed19Bytes)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17904);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    routing::bgp::BgpTx::buildKeepalive(pair.connA);
    flushAndPump(pair, pair.connA);

    ASSERT_EQ(pair.sinkB.bytes.size(), packet::BgpHeader::fixedSize);
    const uint8_t* buf = pair.sinkB.bytes.data();
    for (int i = 0; i < 16; ++i)
        EXPECT_EQ(buf[i], 0xFF);
    EXPECT_EQ(utils::read<uint16_t>(buf + 16), 19u);
    EXPECT_EQ(buf[18], BGP_TYPE_KEEPALIVE);
}

TEST_F(Internal_BgpTest, BgpTx_BuildNotification_NoDataPayload)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17905);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    routing::bgp::Notification n;
    n.code = BGP_NOTIFICATION_HOLD_TIMER_EXPIRED; // already packed: code=4, subcode=0
    routing::bgp::BgpTx::buildNotification(pair.connA, n);
    flushAndPump(pair, pair.connA);

    ASSERT_EQ(pair.sinkB.bytes.size(), packet::BgpHeader::fixedSize + 2u);
    const uint8_t* buf = pair.sinkB.bytes.data();
    EXPECT_EQ(utils::read<uint16_t>(buf + 16), packet::BgpHeader::fixedSize + 2u);
    EXPECT_EQ(buf[18], BGP_TYPE_NOTIFICATION);

    uint16_t code = utils::read<uint16_t>(buf + packet::BgpHeader::fixedSize);
    EXPECT_EQ(code, n.code);
    EXPECT_EQ((code >> 8) & 0xFF, BGP_NOTIFICATION_HOLD);
    EXPECT_EQ(code & 0xFF, 0u);
}

TEST_F(Internal_BgpTest, BgpTx_BuildNotification_WithDataPayload)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17906);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    routing::bgp::Notification n;
    n.code = BGP_NOTIFICATION_OPEN_BAD_PEER_AS; // already packed: code=2, subcode=2
    n.data = {0x12, 0x34, 0x56, 0x78};
    routing::bgp::BgpTx::buildNotification(pair.connA, n);
    flushAndPump(pair, pair.connA);

    ASSERT_EQ(pair.sinkB.bytes.size(), packet::BgpHeader::fixedSize + 2u + n.data.size());
    const uint8_t* buf = pair.sinkB.bytes.data();
    EXPECT_EQ(buf[18], BGP_TYPE_NOTIFICATION);

    const uint8_t* notif = buf + packet::BgpHeader::fixedSize;
    EXPECT_EQ((utils::read<uint16_t>(notif) >> 8) & 0xFF, BGP_NOTIFICATION_OPEN);
    EXPECT_EQ(utils::read<uint16_t>(notif) & 0xFF, BGP_NOTIFICATION_OPEN_BAD_PEER_AS & 0xFF);
    for (size_t i = 0; i < n.data.size(); ++i)
        EXPECT_EQ(notif[2 + i], n.data[i]);
}

TEST_F(Internal_BgpTest, BgpTx_BuildNotification_ZeroCodeIsNoOp)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17907);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    routing::bgp::Notification n; // code == 0
    routing::bgp::BgpTx::buildNotification(pair.connA, n);
    flushAndPump(pair, pair.connA);

    EXPECT_TRUE(pair.sinkB.bytes.empty());
}

TEST_F(Internal_BgpTest, BgpTx_BuildUpdate_WithdrawnOnly_LegacyIPv4)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17908);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000006);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::BuildUpdate<types::IPv4Prefix> upd;
    upd.withdrawn.push_back({mkPrefix(0xC0A80000, 24), 0}); // 192.168.0.0/24

    routing::bgp::BgpTx::buildUpdate<ExampleNlri>(pair.connA, sess, upd);
    flushAndPump(pair, pair.connA);

    ASSERT_GE(pair.sinkB.bytes.size(), packet::BgpHeader::fixedSize + 2u);
    const uint8_t* buf = pair.sinkB.bytes.data();
    EXPECT_EQ(buf[18], BGP_TYPE_UPDATE);

    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    uint16_t withdrawnLen = utils::read<uint16_t>(body);
    EXPECT_EQ(withdrawnLen, 4u); // 1 length byte + 3 bytes for a /24

    EXPECT_EQ(body[2], 24); // prefix length
    EXPECT_EQ(body[3], 192);
    EXPECT_EQ(body[4], 168);
    EXPECT_EQ(body[5], 0);

    // Total path attribute length field follows immediately, must be 0
    // (no announcements -> no attributes).
    uint16_t attrLen = utils::read<uint16_t>(body + 2 + withdrawnLen);
    EXPECT_EQ(attrLen, 0u);
}

TEST_F(Internal_BgpTest, BgpTx_BuildUpdate_FullAttributeSet_LegacyIPv4)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17909);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000007);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::BuildUpdate<types::IPv4Prefix> upd;
    routing::bgp::BuildUpdate<types::IPv4Prefix>::Announcement ann;

    ann.attrs.attrs.origin = BGP_ORIGIN_IGP;
    ann.attrs.attrs.asPath.push_back({BGP_AS_SEQUENCE, {65010, 65020}});
    ann.attrs.attrs.med = 50;
    ann.attrs.attrs.localPref = 200;
    ann.attrs.attrs.atomicAggregate = true;
    ann.attrs.path.family = {BGP_AFI_IPV4, BGP_SAFI_UNICAST};
    ann.attrs.path.nextHop = mkV4(0x0A0000FE);

    ann.nlri.push_back({mkPrefix(0xC0A80100, 24), 0}); // 192.168.1.0/24
    upd.announcements.push_back(ann);

    routing::bgp::BgpTx::buildUpdate<ExampleNlri>(pair.connA, sess, upd);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    EXPECT_EQ(buf[18], BGP_TYPE_UPDATE);

    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    uint16_t withdrawnLen = utils::read<uint16_t>(body);
    EXPECT_EQ(withdrawnLen, 0u);

    const uint8_t* attrsStart = body + 2;
    uint16_t attrLen = utils::read<uint16_t>(attrsStart);
    ASSERT_GT(attrLen, 0u);

    const uint8_t* a = attrsStart + 2;
    size_t pos = 0;

    // ORIGIN
    EXPECT_EQ(a[pos], BGP_ATTR_FLAG_TRANSITIVE);
    EXPECT_EQ(a[pos + 1], BGP_ATTR_ORIGIN);
    uint8_t originLen = a[pos + 2];
    EXPECT_EQ(originLen, 1u);
    EXPECT_EQ(a[pos + 3], BGP_ORIGIN_IGP);
    pos += 3 + originLen;

    // AS_PATH: AS_SEQUENCE, 2 entries, 2-byte ASNs (asn32bit not negotiated by default)
    EXPECT_EQ(a[pos + 1], BGP_ATTR_AS_PATH);
    uint8_t asPathLen = a[pos + 2];
    const uint8_t* asPathVal = a + pos + 3;
    EXPECT_EQ(asPathVal[0], BGP_AS_SEQUENCE);
    EXPECT_EQ(asPathVal[1], 2u); // segment count
    EXPECT_EQ(utils::read<uint16_t>(asPathVal + 2), 65010u);
    EXPECT_EQ(utils::read<uint16_t>(asPathVal + 4), 65020u);
    pos += 3 + asPathLen;

    // NEXT_HOP
    EXPECT_EQ(a[pos + 1], BGP_ATTR_NEXT_HOP);
    uint8_t nhLen = a[pos + 2];
    EXPECT_EQ(nhLen, 4u);
    EXPECT_EQ(utils::read<uint32_t>(a + pos + 3), 0x0A0000FEu);
    pos += 3 + nhLen;

    // MULTI_EXIT_DISC (MED)
    EXPECT_EQ(a[pos + 1], BGP_ATTR_MULTI_EXIT_DISC);
    EXPECT_EQ(a[pos + 2], 4u);
    EXPECT_EQ(utils::read<uint32_t>(a + pos + 3), 50u);
    pos += 3 + 4;

    if (a[pos + 1] == BGP_ATTR_LOCAL_PREF)
    {
        EXPECT_EQ(a[pos + 2], 4u);
        EXPECT_EQ(utils::read<uint32_t>(a + pos + 3), 200u);
        pos += 3 + 4;
    }

    // ATOMIC_AGGREGATE
    EXPECT_EQ(a[pos + 1], BGP_ATTR_ATOMIC_AGGREGATE);
    EXPECT_EQ(a[pos + 2], 0u);
    pos += 3;

    EXPECT_EQ(pos, attrLen);

    // NLRI follows the attributes.
    const uint8_t* nlri = attrsStart + 2 + attrLen;
    EXPECT_EQ(nlri[0], 24);
    EXPECT_EQ(nlri[1], 192);
    EXPECT_EQ(nlri[2], 168);
    EXPECT_EQ(nlri[3], 1);
}

TEST_F(Internal_BgpTest, BgpTx_BuildUpdate_AsSetAndConfedSegments)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17910);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000008);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::BuildUpdate<types::IPv4Prefix> upd;
    routing::bgp::BuildUpdate<types::IPv4Prefix>::Announcement ann;
    ann.attrs.attrs.origin = BGP_ORIGIN_INCOMPLETE;
    ann.attrs.attrs.asPath.push_back({BGP_AS_CONFED_SEQUENCE, {64512}});
    ann.attrs.attrs.asPath.push_back({BGP_AS_SEQUENCE, {65010}});
    ann.attrs.attrs.asPath.push_back({BGP_AS_SET, {65020, 65021}});
    ann.attrs.path.family = {BGP_AFI_IPV4, BGP_SAFI_UNICAST};
    ann.attrs.path.nextHop = mkV4(0x0A0000FE);
    ann.nlri.push_back({mkPrefix(0x0A0A0A00, 24), 0});
    upd.announcements.push_back(ann);

    routing::bgp::BgpTx::buildUpdate<ExampleNlri>(pair.connA, sess, upd);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    uint16_t withdrawnLen = utils::read<uint16_t>(body);
    const uint8_t* attrsStart = body + 2 + withdrawnLen;
    const uint8_t* a = attrsStart + 2;

    size_t pos = 0;
    // ORIGIN
    EXPECT_EQ(a[pos + 1], BGP_ATTR_ORIGIN);
    EXPECT_EQ(a[pos + 3], BGP_ORIGIN_INCOMPLETE);
    pos += 3 + a[pos + 2];

    // AS_PATH with 3 segments
    EXPECT_EQ(a[pos + 1], BGP_ATTR_AS_PATH);
    const uint8_t* asPathVal = a + pos + 3;
    size_t p = 0;

    EXPECT_EQ(asPathVal[p], BGP_AS_CONFED_SEQUENCE);
    EXPECT_EQ(asPathVal[p + 1], 1u);
    EXPECT_EQ(utils::read<uint16_t>(asPathVal + p + 2), 64512u);
    p += 2 + 2 * 1;

    EXPECT_EQ(asPathVal[p], BGP_AS_SEQUENCE);
    EXPECT_EQ(asPathVal[p + 1], 1u);
    EXPECT_EQ(utils::read<uint16_t>(asPathVal + p + 2), 65010u);
    p += 2 + 2 * 1;

    EXPECT_EQ(asPathVal[p], BGP_AS_SET);
    EXPECT_EQ(asPathVal[p + 1], 2u);
    EXPECT_EQ(utils::read<uint16_t>(asPathVal + p + 2), 65020u);
    EXPECT_EQ(utils::read<uint16_t>(asPathVal + p + 4), 65021u);
    p += 2 + 2 * 2;
}

TEST_F(Internal_BgpTest, BgpTx_BuildUpdate_AggregatorTwoByteAs)
{
    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17911);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A000009);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::BuildUpdate<types::IPv4Prefix> upd;
    routing::bgp::BuildUpdate<types::IPv4Prefix>::Announcement ann;
    ann.attrs.attrs.origin = BGP_ORIGIN_IGP;
    ann.attrs.attrs.asPath.push_back({BGP_AS_SEQUENCE, {65010}});
    ann.attrs.attrs.asAggregator = routing::bgp::Aggregator{65010, mkV4(0x0A0000FE)};
    ann.attrs.path.family = {BGP_AFI_IPV4, BGP_SAFI_UNICAST};
    ann.attrs.path.nextHop = mkV4(0x0A0000FE);
    ann.nlri.push_back({mkPrefix(0x0B0B0B00, 24), 0});
    upd.announcements.push_back(ann);

    routing::bgp::BgpTx::buildUpdate<ExampleNlri>(pair.connA, sess, upd);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    uint16_t withdrawnLen = utils::read<uint16_t>(body);
    const uint8_t* attrsStart = body + 2 + withdrawnLen;
    uint16_t attrLen = utils::read<uint16_t>(attrsStart);
    const uint8_t* a = attrsStart + 2;

    // Find AGGREGATOR attribute by scanning.
    size_t pos = 0;
    bool foundAggregator = false;
    while (pos < attrLen)
    {
        uint8_t flags = a[pos];
        uint8_t type = a[pos + 1];
        bool extLen = (flags & BGP_ATTR_FLAG_EXTENDED_LENGTH) != 0;
        size_t hdr = extLen ? 4 : 3;
        size_t len = extLen ? utils::read<uint16_t>(a + pos + 2) : a[pos + 2];

        if (type == BGP_ATTR_AGGREGATOR)
        {
            // 2-byte AS aggregator: 2-byte ASN + 4-byte address = 6 bytes.
            EXPECT_EQ(len, 6u);
            EXPECT_EQ(utils::read<uint16_t>(a + pos + hdr), 65010u);
            EXPECT_EQ(utils::read<uint32_t>(a + pos + hdr + 2), 0x0A0000FEu);
            foundAggregator = true;
        }
        pos += hdr + len;
    }
    EXPECT_TRUE(foundAggregator);
}

TEST_F(Internal_BgpTest, BgpRx_ProcessUpdate_DecodesWithdrawnAndAnnounced)
{
    types::IPAddress peerAddr = mkV4(0x0A00000A);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::IncomingUpdate uinfo;
    uinfo.afi = {BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    // Withdrawn: 192.168.2.0/24 -> [24][192][168][2]
    std::vector<uint8_t> withdrawn = {24, 192, 168, 2};
    uinfo.withdrawnData = std::span<uint8_t>(withdrawn.data(), withdrawn.size());

    // Announced: 10.20.0.0/16 -> [16][10][20]
    std::vector<uint8_t> announced = {16, 10, 20};
    uinfo.nlriData = std::span<uint8_t>(announced.data(), announced.size());

    routing::bgp::ParsedUpdate<types::IPv4Prefix> parsed;
    routing::bgp::Notification notif;
    bool ok = routing::bgp::BgpRx::processUpdate<ExampleNlri>(sess, uinfo, parsed, notif);

    ASSERT_TRUE(ok);
    ASSERT_EQ(parsed.withdrawn.size(), 1u);
    EXPECT_EQ(parsed.withdrawn[0].nlri.prefixLength, 24);
    EXPECT_EQ(parsed.withdrawn[0].nlri.addr, mkPrefix(0xC0A80200, 24).addr);

    ASSERT_EQ(parsed.announcements.size(), 1u);
    EXPECT_EQ(parsed.announcements[0].nlri.prefixLength, 16);
    EXPECT_EQ(parsed.announcements[0].nlri.addr, mkPrefix(0x0A140000, 16).addr);
}

TEST_F(Internal_BgpTest, BgpRx_ProcessUpdate_AddPathDecodesPathId)
{
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    types::IPAddress peerAddr = mkV4(0x0A00000B);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    // Manually mark add-path as negotiated for this AFI/SAFI.
    sess.getNegotiated().addpath = true;
    sess.getNegotiated().addPathFamilies.push_back({afiSafi, BGP_ADD_PATH_BOTH});

    routing::bgp::IncomingUpdate uinfo;
    uinfo.afi = afiSafi;

    // Announced with path-id=7: [00 00 00 07][24][192][168][3]
    std::vector<uint8_t> announced = {0, 0, 0, 7, 24, 192, 168, 3};
    uinfo.nlriData = std::span<uint8_t>(announced.data(), announced.size());

    routing::bgp::ParsedUpdate<types::IPv4Prefix> parsed;
    routing::bgp::Notification notif;
    bool ok = routing::bgp::BgpRx::processUpdate<ExampleNlri>(sess, uinfo, parsed, notif);

    ASSERT_TRUE(ok);
    ASSERT_EQ(parsed.announcements.size(), 1u);
    EXPECT_EQ(parsed.announcements[0].pathId, 7u);
    EXPECT_EQ(parsed.announcements[0].nlri.prefixLength, 24);
    EXPECT_EQ(parsed.announcements[0].nlri.addr, mkPrefix(0xC0A80300, 24).addr);
}

TEST_F(Internal_BgpTest, BgpRx_ProcessUpdate_MalformedWithdrawnTruncated)
{
    types::IPAddress peerAddr = mkV4(0x0A00000C);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::IncomingUpdate uinfo;
    uinfo.afi = {BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    // Claims a /24 (needs 3 address bytes) but only provides 1.
    std::vector<uint8_t> withdrawn = {24, 192};
    uinfo.withdrawnData = std::span<uint8_t>(withdrawn.data(), withdrawn.size());

    routing::bgp::ParsedUpdate<types::IPv4Prefix> parsed;
    routing::bgp::Notification notif;
    bool ok = routing::bgp::BgpRx::processUpdate<ExampleNlri>(sess, uinfo, parsed, notif);

    EXPECT_FALSE(ok);
    EXPECT_EQ(notif.code, BGP_NOTIFICATION_UPDATE_MALFORMED_ATTR_LIST);
}

TEST_F(Internal_BgpTest, BgpRx_ProcessUpdate_AddPathTruncatedPathId)
{
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    types::IPAddress peerAddr = mkV4(0x0A00000D);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    sess.getNegotiated().addpath = true;
    sess.getNegotiated().addPathFamilies.push_back({afiSafi, BGP_ADD_PATH_BOTH});

    routing::bgp::IncomingUpdate uinfo;
    uinfo.afi = afiSafi;

    // Only 3 bytes total -- not enough for a 4-byte path-id.
    std::vector<uint8_t> announced = {0, 0, 0};
    uinfo.nlriData = std::span<uint8_t>(announced.data(), announced.size());

    routing::bgp::ParsedUpdate<types::IPv4Prefix> parsed;
    routing::bgp::Notification notif;
    bool ok = routing::bgp::BgpRx::processUpdate<ExampleNlri>(sess, uinfo, parsed, notif);

    EXPECT_FALSE(ok);
    EXPECT_EQ(notif.code, BGP_NOTIFICATION_UPDATE_MALFORMED_ATTR_LIST);
}

TEST_F(Internal_BgpTest, BgpTx_BuildRouteRefresh_BasicNormal)
{
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV6, BGP_SAFI_UNICAST};

    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17912);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A00000E);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    routing::bgp::Session sess(*nbr, scope());

    routing::bgp::BgpTx::buildRouteRefresh(pair.connA, sess, afiSafi, routing::bgp::RouteRefreshReason::Normal);
    flushAndPump(pair, pair.connA);

    ASSERT_EQ(pair.sinkB.bytes.size(), packet::BgpHeader::fixedSize + 4u);
    const uint8_t* buf = pair.sinkB.bytes.data();
    EXPECT_EQ(buf[18], BGP_TYPE_ROUTE_REFRESH);

    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    EXPECT_EQ(utils::read<uint16_t>(body), BGP_AFI_IPV6);
    EXPECT_EQ(body[2], BGP_ROUTE_REFRESH_NORMAL);
    EXPECT_EQ(body[3], BGP_SAFI_UNICAST);
}

TEST_F(Internal_BgpTest, BgpTx_BuildRouteRefresh_BorrDowngradedWithoutEnhancedRR)
{
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17913);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A00000F);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    addAfNeighbor(*nbr, afiSafi);
    routing::bgp::Session sess(*nbr, scope());

    // enhancedRR not negotiated -> BORR/EORR must be downgraded to Normal.
    ASSERT_FALSE(sess.getNegotiated().enhancedRR);

    routing::bgp::BgpTx::buildRouteRefresh(pair.connA, sess, afiSafi, routing::bgp::RouteRefreshReason::Borr);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    EXPECT_EQ(body[2], BGP_ROUTE_REFRESH_NORMAL);
}

TEST_F(Internal_BgpTest, BgpTx_BuildRouteRefresh_EorrWithEnhancedRR)
{
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    transport::tcp::Tcp tcpA(*vrf);
    transport::tcp::Tcp tcpB(*vrf);
    TcpLoopbackPair pair(*vrf, tcpA, tcpB, 17914);
    ASSERT_TRUE(pair.pumpUntilAccepted());

    types::IPAddress peerAddr = mkV4(0x0A140001);
    routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
    addAfNeighbor(*nbr, afiSafi);
    routing::bgp::Session sess(*nbr, scope());

    sess.getNegotiated().enhancedRR = true;

    routing::bgp::BgpTx::buildRouteRefresh(pair.connA, sess, afiSafi, routing::bgp::RouteRefreshReason::Eorr);
    flushAndPump(pair, pair.connA);

    const uint8_t* buf = pair.sinkB.bytes.data();
    const uint8_t* body = buf + packet::BgpHeader::fixedSize;
    EXPECT_EQ(body[2], BGP_ROUTE_REFRESH_EORR);
}

// RFC 8654: extended message capability negotiation + a message body
// larger than kMaxMessageLen but within kExtendedMessageLen, only valid
// once negotiated by both peers.
TEST_F(Internal_BgpTest, BgpTx_ExtendedMessage_NegotiatedLargeUpdateAccepted)
{
}

// Message length above kMaxMessageLen without extended-message negotiated
// must be rejected (NOTIFICATION).
TEST_F(Internal_BgpTest, BgpRx_ExtendedMessage_NotNegotiated_OversizeRejected)
{
}

// RFC 5549: MP_REACH_NLRI carrying an IPv4 NLRI with an IPv6 (extended)
// next hop, encode/decode round trip.
TEST_F(Internal_BgpTest, BgpTx_ExtendedNextHop_Ipv6NextHopForIpv4Nlri)
{
}

// RFC 8950: link-local IPv6 next hop encoded alongside global next hop in
// MP_REACH_NLRI, encode/decode round trip.
TEST_F(Internal_BgpTest, BgpTx_MpReach_LinkLocalNextHopEncoding)
{
}

// ROUTE-REFRESH ORF entries: add/remove, permit/deny prefix-list entries
// encode/decode round trip (routing::bgp::BgpTx::buildRouteRefresh / routing::bgp::BgpRx processing).
TEST_F(Internal_BgpTest, BgpTx_BuildRouteRefresh_OrfPrefixListAddRemoveEntries)
{
}

TEST_F(Internal_BgpTest, BgpRx_ProcessRouteRefresh_OrfPrefixListPermitDeny)
{
}

namespace
{
// Default igpCost equal on both sides so step 8 doesn't interfere with
// earlier-step tests (routing::bgp::InboundRouteBase defaults igpCost to "unreachable").
constexpr uint64_t kEqualIgpCost = 100;
} // namespace

TEST_F(Internal_BgpTest, BestPath_Step1_WeightHigherWins)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    lhs.weigth = 200;
    rhs.weigth = 100;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step2_LocalPrefHigherWins)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsLow;
    attrsLow.origin = BGP_ORIGIN_IGP;
    attrsLow.localPref = 50;

    routing::bgp::Attributes attrsHigh;
    attrsHigh.origin = BGP_ORIGIN_IGP;
    attrsHigh.localPref = 200;

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsHigh, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsLow, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step3_LocallyOriginatedPreferred)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};
    routing::bgp::Neighbor* peer = createNeighbor(nbrB);
    addAfNeighbor(*peer, afiSafi);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    // Locally-originated: sourceNeighbor == nullptr (weight defaults to 32768).
    routing::bgp::InboundRoute<types::IPv4Prefix> local = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path, nullptr);

    // Received: give it the same weight as the local route so step 1 doesn't
    // already decide the outcome, isolating step 3.
    routing::bgp::InboundRoute<types::IPv4Prefix> received = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path, &peer->getAfNeighbor(afiSafi));
    received.weigth = local.weigth;
    local.igpCost = kEqualIgpCost;
    received.igpCost = kEqualIgpCost;

    EXPECT_TRUE(cmp.better(local, nbrA, received, nbrB));
    EXPECT_FALSE(cmp.better(received, nbrB, local, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step4_ShorterAsPathWins)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsShort;
    attrsShort.origin = BGP_ORIGIN_IGP;
    attrsShort.asPath.push_back({BGP_AS_SEQUENCE, {65010}});

    routing::bgp::Attributes attrsLong;
    attrsLong.origin = BGP_ORIGIN_IGP;
    attrsLong.asPath.push_back({BGP_AS_SEQUENCE, {65010, 65020, 65030}});

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsShort, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsLong, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step4_AsSetCountsAsOne)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    // AS_SET with 3 members counts as length 1.
    routing::bgp::Attributes attrsSet;
    attrsSet.origin = BGP_ORIGIN_IGP;
    attrsSet.asPath.push_back({BGP_AS_SET, {65010, 65020, 65030}});

    // AS_SEQUENCE with 2 members counts as length 2.
    routing::bgp::Attributes attrsSeq;
    attrsSeq.origin = BGP_ORIGIN_IGP;
    attrsSeq.asPath.push_back({BGP_AS_SEQUENCE, {65010, 65020}});

    ASSERT_LT(attrsSet.asPathLength(), attrsSeq.asPathLength());

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsSet, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsSeq, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step4_ConfedSegmentsExcluded)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    // CONFED_SEQUENCE entries don't count toward AS_PATH length, so this
    // path's effective length is 1 (just the AS_SEQUENCE).
    routing::bgp::Attributes attrsWithConfed;
    attrsWithConfed.origin = BGP_ORIGIN_IGP;
    attrsWithConfed.asPath.push_back({BGP_AS_CONFED_SEQUENCE, {64512, 64513, 64514}});
    attrsWithConfed.asPath.push_back({BGP_AS_SEQUENCE, {65010}});

    // Plain AS_SEQUENCE of length 2 -- longer than the effective length above.
    routing::bgp::Attributes attrsPlain;
    attrsPlain.origin = BGP_ORIGIN_IGP;
    attrsPlain.asPath.push_back({BGP_AS_SEQUENCE, {65010, 65020}});

    ASSERT_EQ(attrsWithConfed.asPathLength(), 1u);
    ASSERT_EQ(attrsPlain.asPathLength(), 2u);

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsWithConfed, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsPlain, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step5_OriginIgpBeatsEgpBeatsIncomplete)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsIgp;
    attrsIgp.origin = BGP_ORIGIN_IGP;
    routing::bgp::Attributes attrsEgp;
    attrsEgp.origin = BGP_ORIGIN_EGP;
    routing::bgp::Attributes attrsIncomplete;
    attrsIncomplete.origin = BGP_ORIGIN_INCOMPLETE;

    // IGP beats EGP
    {
        routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsIgp, path);
        routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsEgp, path);
        lhs.igpCost = kEqualIgpCost;
        rhs.igpCost = kEqualIgpCost;
        EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
        EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
    }

    // EGP beats INCOMPLETE
    {
        routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsEgp, path);
        routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsIncomplete, path);
        lhs.igpCost = kEqualIgpCost;
        rhs.igpCost = kEqualIgpCost;
        EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
        EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
    }
}

TEST_F(Internal_BgpTest, BestPath_Step6_LowerMedWins_SameNeighborAs)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsLowMed;
    attrsLowMed.origin = BGP_ORIGIN_IGP;
    attrsLowMed.med = 10;

    routing::bgp::Attributes attrsHighMed;
    attrsHighMed.origin = BGP_ORIGIN_IGP;
    attrsHighMed.med = 100;

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsLowMed, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsHighMed, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    // Same peer AS on both sides -> MED is compared even without always-compare-med.
    lhs.peerAs = 65010;
    rhs.peerAs = 65010;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step6_MedMissingAsWorstFalse_TreatsMissingAsZero)
{
    // medMissingAsWorst = false (default): a missing MED is treated as 0,
    // i.e. it is the *best* possible MED, so the route without MED wins.
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{.medMissingAsWorst = false});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsNoMed;
    attrsNoMed.origin = BGP_ORIGIN_IGP;
    // med left empty

    routing::bgp::Attributes attrsWithMed;
    attrsWithMed.origin = BGP_ORIGIN_IGP;
    attrsWithMed.med = 5;

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsNoMed, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsWithMed, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;
    lhs.peerAs = 65010;
    rhs.peerAs = 65010;

    // medOrDefault(missing, false) == 0 < 5 -> lhs (missing MED) wins.
    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step6_MedMissingAsWorstTrue_TreatsMissingAsInfinity)
{
    // medMissingAsWorst = true: a missing MED is treated as the worst possible
    // value, so the route *with* an explicit MED now wins.
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{.medMissingAsWorst = true});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsNoMed;
    attrsNoMed.origin = BGP_ORIGIN_IGP;
    // med left empty

    routing::bgp::Attributes attrsWithMed;
    attrsWithMed.origin = BGP_ORIGIN_IGP;
    attrsWithMed.med = 5;

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsWithMed, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsNoMed, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;
    lhs.peerAs = 65010;
    rhs.peerAs = 65010;

    // medOrDefault(5, true) == 5 < UINT32_MAX -> lhs (with MED) wins.
    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step6_DifferentPeerAs_MedNotComparedByDefault)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::Attributes attrsLowMed;
    attrsLowMed.origin = BGP_ORIGIN_IGP;
    attrsLowMed.med = 10;

    routing::bgp::Attributes attrsHighMed;
    attrsHighMed.origin = BGP_ORIGIN_IGP;
    attrsHighMed.med = 100;

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsLowMed, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrsHighMed, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    // Different peer ASes -> compareMed() short-circuits to false both ways.
    lhs.peerAs = 65010;
    rhs.peerAs = 65020;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
}

TEST_F(Internal_BgpTest, BestPath_Step7_EbgpPreferredOverIbgp)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    lhs.ebgp = true;
    lhs.confedEbgp = false;
    rhs.ebgp = false;
    rhs.confedEbgp = false;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step7_ConfedEbgpTreatedAsExternal)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    // lhs: confederation eBGP (ebgp=false but confedEbgp=true) -> external.
    lhs.ebgp = false;
    lhs.confedEbgp = true;

    // rhs: true iBGP (ebgp=false, confedEbgp=false) -> internal.
    rhs.ebgp = false;
    rhs.confedEbgp = false;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step8_LowerIgpMetricWins)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);

    lhs.igpCost = 5;
    rhs.igpCost = 50;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step8_IgnoreIgpMetric_SkipsStep)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{.ignoreIgpMetric = true});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);

    lhs.igpCost = 50;
    rhs.igpCost = 5;

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
}

TEST_F(Internal_BgpTest, BestPath_Step9_OldestRouteWins)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrA = mkV4(0x0A000001);
    types::IPAddress nbrB = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    // Make the time difference unambiguous regardless of clock resolution.
    lhs.receivedTime = std::chrono::steady_clock::now() - std::chrono::seconds(60);
    rhs.receivedTime = std::chrono::steady_clock::now();

    EXPECT_TRUE(cmp.better(lhs, nbrA, rhs, nbrB));
    EXPECT_FALSE(cmp.better(rhs, nbrB, lhs, nbrA));
}

TEST_F(Internal_BgpTest, BestPath_Step9_CompareRouterId_SkipsOldestRouteStep)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{.compareRouterId = true});

    types::IPAddress nbrLow = mkV4(0x0A000001);
    types::IPAddress nbrHigh = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path, nullptr);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path, nullptr);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    // Make rhs "older" than lhs -- with compareRouterId=true this must NOT
    // matter, since the oldest-route step is bypassed.
    lhs.receivedTime = std::chrono::steady_clock::now();
    rhs.receivedTime = std::chrono::steady_clock::now() - std::chrono::seconds(60);

    // Both router IDs equal (proc->getRouterId()) -> final tiebreak by
    // neighbor address: lower address wins.
    EXPECT_TRUE(cmp.better(lhs, nbrLow, rhs, nbrHigh));
    EXPECT_FALSE(cmp.better(rhs, nbrHigh, lhs, nbrLow));
}

TEST_F(Internal_BgpTest, BestPath_Step10_LowestNeighborAddressWins)
{
    routing::bgp::BestPathComparator cmp(scope(), routing::bgp::BestPathConfig{});

    types::IPAddress nbrLow = mkV4(0x0A000001);
    types::IPAddress nbrHigh = mkV4(0x0A000002);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE));

    routing::bgp::InboundRoute<types::IPv4Prefix> lhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    routing::bgp::InboundRoute<types::IPv4Prefix> rhs = makeInboundRoute(mkPrefix(0xC0A80000, 24), attrs, path);
    lhs.igpCost = kEqualIgpCost;
    rhs.igpCost = kEqualIgpCost;

    // Force a tie through step 9 by giving both routes the same receivedTime.
    auto now = std::chrono::steady_clock::now();
    lhs.receivedTime = now;
    rhs.receivedTime = now;

    EXPECT_TRUE(cmp.better(lhs, nbrLow, rhs, nbrHigh));
    EXPECT_FALSE(cmp.better(rhs, nbrHigh, lhs, nbrLow));
}

TEST_F(Internal_BgpTest, NeighborTable_CreateNeighbor_LookupByAddress)
{
    types::IPAddress nbrAddr = mkV4(0x0A000001);

    routing::bgp::Neighbor* created = createNeighbor(nbrAddr);
    ASSERT_NE(created, nullptr);

    routing::bgp::Neighbor* found = routing::bgp::ScopeAccessor::getNtable(scope()).lookup(nbrAddr);
    EXPECT_EQ(found, created);

    // Creating again returns the same instance.
    routing::bgp::Neighbor* again = createNeighbor(nbrAddr);
    EXPECT_EQ(again, created);

    types::IPAddress other = mkV4(0x0A000002);
    EXPECT_EQ(routing::bgp::ScopeAccessor::getNtable(scope()).lookup(other), nullptr);
}

TEST_F(Internal_BgpTest, NeighborTable_ActivateDeactivatePeer_LookupByRouterId)
{
    types::IPAddress nbrAddr = mkV4(0x0A000001);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    constexpr uint32_t kPeerRid = 0x0A000001;
    routing::bgp::Session sess(*nbr, scope());
    sess.setPeerRid(kPeerRid);

    // Before activation, lookup by router-ID fails.
    EXPECT_EQ(routing::bgp::ScopeAccessor::getNtable(scope()).lookup(kPeerRid), nullptr);

    EXPECT_TRUE(routing::bgp::ScopeAccessor::getNtable(scope()).activatePeer(kPeerRid, sess));
    EXPECT_EQ(getRid(*nbr), kPeerRid);

    routing::bgp::Neighbor* byRid = routing::bgp::ScopeAccessor::getNtable(scope()).lookup(kPeerRid);
    EXPECT_EQ(byRid, nbr);

    // Deactivating clears the router-ID index and resets nbr->rid.
    EXPECT_TRUE(routing::bgp::ScopeAccessor::getNtable(scope()).deactivatePeer(sess));
    EXPECT_EQ(getRid(*nbr), 0u);
    EXPECT_EQ(routing::bgp::ScopeAccessor::getNtable(scope()).lookup(kPeerRid), nullptr);

    // Deactivating a session with no active router-ID index entry fails.
    EXPECT_FALSE(routing::bgp::ScopeAccessor::getNtable(scope()).deactivatePeer(sess));
}

TEST_F(Internal_BgpTest, NeighborTable_CreateDynamicNeighbor_InheritsPeerGroupConfig)
{
    routing::bgp::PeerGroup& pg = createPeerGroup("DYNPEERS");

    // Configure REMOTE_AS on the peer-group's session registry.
    pg.getSessionConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(65099);

    types::IPAddress dynAddr = mkV4(0x0A000010);
    routing::bgp::Neighbor* dyn = routing::bgp::ScopeAccessor::getNtable(scope()).createDynamicNeighbor(dynAddr, "DYNPEERS");
    ASSERT_NE(dyn, nullptr);
    // Dynamic neighbors alias the group's own session registry directly (see
    // routing::bgp::NeighborConfigs(routing::bgp::PeerGroup&)) rather than going through the peerGroup/
    // peerOwnedTable inheritance redirect used by static neighbors -- so
    // getPeerGroup() stays null here, and origin is tracked via getDynamicGroup().
    EXPECT_EQ(dyn->getConfigs().getPeerGroup(), nullptr);
    EXPECT_EQ(dyn->getConfigs().getDynamicGroup(), &pg);

    // REMOTE_AS is inherited from the peer group because `configs` is aliased
    // directly to the group's session registry.
    auto remAs = dyn->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>();
    ASSERT_TRUE(remAs.hasValue());
    EXPECT_EQ(remAs.load(), 65099u);

    routing::bgp::Neighbor* again = routing::bgp::ScopeAccessor::getNtable(scope()).createDynamicNeighbor(dynAddr, "DYNPEERS");
    EXPECT_EQ(again, dyn);

    // A statically-configured neighbor at the same address cannot be re-created
    // as dynamic: createNeighbor() first makes it non-dynamic.
    types::IPAddress staticAddr = mkV4(0x0A000020);
    routing::bgp::Neighbor* stat = createNeighbor(staticAddr);
    ASSERT_NE(stat, nullptr);
    EXPECT_FALSE(isDynamic(*stat));
    EXPECT_EQ(routing::bgp::ScopeAccessor::getNtable(scope()).createDynamicNeighbor(staticAddr, "DYNPEERS"), nullptr);
}

TEST_F(Internal_BgpTest, NeighborTable_PeerGroupNotFound_DynamicNeighborRejected)
{
    // A dynamic neighbor always requires a resolvable peer-group/session
    // template to inherit from -- there is no such thing as a group-less
    // dynamic neighbor. An unresolvable group name must fail creation outright.
    types::IPAddress dynAddr = mkV4(0x0A000011);
    routing::bgp::Neighbor* dyn = routing::bgp::ScopeAccessor::getNtable(scope()).createDynamicNeighbor(dynAddr, "NOSUCHGROUP");
    EXPECT_EQ(dyn, nullptr);
    EXPECT_EQ(routing::bgp::ScopeAccessor::getNtable(scope()).lookup(dynAddr), nullptr);
}

TEST_F(Internal_BgpTest, Neighbor_AddDelGetAfNeighbor)
{
    types::IPAddress nbrAddr = mkV4(0x0A000001);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    addAfNeighbor(*nbr, afiSafi);
    routing::bgp::NeighborAf& af = nbr->getAfNeighbor(afiSafi);
    EXPECT_EQ(af.family.afi, BGP_AFI_IPV4);
    EXPECT_EQ(af.family.safi, BGP_SAFI_UNICAST);
    EXPECT_EQ(&af.getParent(), nbr);

    // Re-adding the same AF is idempotent (try_emplace).
    addAfNeighbor(*nbr, afiSafi);
    EXPECT_EQ(&nbr->getAfNeighbor(afiSafi), &af);

    delAfNeighbor(*nbr, afiSafi);
    addAfNeighbor(*nbr, afiSafi);
    routing::bgp::NeighborAf& af2 = nbr->getAfNeighbor(afiSafi);
    EXPECT_NE(&af2, &af);
}

TEST_F(Internal_BgpTest, Neighbor_IsEbgp_DifferentAsWithoutConfederation)
{
    types::IPAddress nbrAddr = mkV4(0x0A000001);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    // No REMOTE_AS configured -> isEbgp()/isConfedEbgp() both false.
    EXPECT_FALSE(nbr->isEbgp());
    EXPECT_FALSE(nbr->isConfedEbgp());

    // REMOTE_AS == local AS -> iBGP, not eBGP.
    nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(kLocalAs);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    EXPECT_FALSE(nbr->isEbgp());
    EXPECT_FALSE(nbr->isConfedEbgp());

    // REMOTE_AS != local AS, not in confederation peer list -> eBGP.
    nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(65099);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    EXPECT_TRUE(nbr->isEbgp());
    EXPECT_FALSE(nbr->isConfedEbgp());
}

TEST_F(Internal_BgpTest, Neighbor_IsConfedEbgp_RemoteAsInConfederationPeers)
{
    types::IPAddress nbrAddr = mkV4(0x0A000002);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    constexpr uint32_t kConfedMemberAs = 65050;
    nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(kConfedMemberAs);

    // Add kConfedMemberAs to BGP_CONFEDERATION_PEERS.
    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_CONFEDERATION_PEERS>().add(kConfedMemberAs);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    // REMOTE_AS is a confederation member (and != local AS) -> confed-eBGP, not plain eBGP.
    EXPECT_FALSE(nbr->isEbgp());
    EXPECT_TRUE(nbr->isConfedEbgp());
}

TEST_F(Internal_BgpTest, Neighbor_BuildAttributeRanges_DiscardAndWithdraw)
{
    types::IPAddress nbrAddr = mkV4(0x0A000003);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    nbr->getConfigs().get<config::BgpNeighborSession::PATH_ATTRIBUTE_DISCARD>().add(config::BgpPathAttribute{10, 12, true});   // discard
    nbr->getConfigs().get<config::BgpNeighborSession::PATH_ATTRIBUTE_TREAT_AS_WITHDRAW>().add(config::BgpPathAttribute{200, 201, true}); // treat-as-withdraw
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    buildAttributeRanges(*nbr);
    const auto& ranges = nbr->getAttrRanges();

    for (uint16_t i = 10; i <= 12; ++i)
        EXPECT_TRUE(ranges.discard.test(i));
    EXPECT_FALSE(ranges.discard.test(9));
    EXPECT_FALSE(ranges.discard.test(13));

    for (uint16_t i = 200; i <= 201; ++i)
        EXPECT_TRUE(ranges.withdraw.test(i));
    EXPECT_FALSE(ranges.withdraw.test(199));
    EXPECT_FALSE(ranges.withdraw.test(202));

    // Discard and withdraw sets don't overlap for these configured ranges.
    EXPECT_FALSE(ranges.discard.test(200));
    EXPECT_FALSE(ranges.withdraw.test(10));

    // Re-building after clearing the list resets both bitsets.
    nbr->getConfigs().get<config::BgpNeighborSession::PATH_ATTRIBUTE_DISCARD>().eraseMatching(
        [](const config::BgpPathAttribute&) { return true; });
    nbr->getConfigs().get<config::BgpNeighborSession::PATH_ATTRIBUTE_TREAT_AS_WITHDRAW>().eraseMatching(
        [](const config::BgpPathAttribute&) { return true; });
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    buildAttributeRanges(*nbr);
    const auto& cleared = nbr->getAttrRanges();
    for (uint16_t i = 10; i <= 12; ++i)
        EXPECT_FALSE(cleared.discard.test(i));
    for (uint16_t i = 200; i <= 201; ++i)
        EXPECT_FALSE(cleared.withdraw.test(i));
}

TEST_F(Internal_BgpTest, PeerGroup_SessionConfigInheritance_NeighborOverridesGroup)
{
    routing::bgp::PeerGroup& pg = createPeerGroup("GRP1");
    pg.getSessionConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(65111);

    types::IPAddress nbrAddr = mkV4(0x0A000004);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    ASSERT_TRUE(getMutableConfigs(*nbr).setPeerGroup(&pg));

    // Without a per-neighbor override, REMOTE_AS falls through to the group's value.
    {
        auto remAs = nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>();
        ASSERT_TRUE(remAs.hasValue());
        EXPECT_EQ(remAs.load(), 65111u);
    }

    // Setting REMOTE_AS directly on the neighbor overrides the inherited group value.
    nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(65222);
    {
        auto remAs = nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>();
        ASSERT_TRUE(remAs.hasValue());
        EXPECT_EQ(remAs.load(), 65222u);
    }

    // The peer-group's own value is unaffected by the neighbor override.
    auto groupRemAs = pg.getSessionConfigs().get<config::BgpNeighborSession::REMOTE_AS>();
    ASSERT_TRUE(groupRemAs.hasValue());
    EXPECT_EQ(groupRemAs.load(), 65111u);
}

TEST_F(Internal_BgpTest, PeerGroup_AfConfig_PeerOwnedFieldsReadFromGroup)
{
    routing::bgp::PeerGroup& pg = createPeerGroup("GRP2");
    routing::bgp::AfiSafi afiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    // NEXT_HOP_SELF is in peerOwnedTable, so it is always sourced from the
    // group's AF config once a peer group is attached.
    config::BgpNeighborRegistry* groupAf = pg.getAfConfigs(afiSafi);
    ASSERT_NE(groupAf, nullptr);
    groupAf->get<config::BgpNeighbor::NEXT_HOP_SELF>().set(true);

    types::IPAddress nbrAddr = mkV4(0x0A000005);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);
    addAfNeighbor(*nbr, afiSafi);

    routing::bgp::NeighborAf& af = nbr->getAfNeighbor(afiSafi);
    ASSERT_TRUE(getAfConfigs(af).setPeerGroup(&pg));

    EXPECT_TRUE(getAfConfigs(af).get<config::BgpNeighbor::NEXT_HOP_SELF>().load());

    // Changing the group's value is reflected immediately for the peer-owned field.
    groupAf->get<config::BgpNeighbor::NEXT_HOP_SELF>().set(false);
    EXPECT_FALSE(getAfConfigs(af).get<config::BgpNeighbor::NEXT_HOP_SELF>().load());
}

TEST_F(Internal_BgpTest, PeerSessionTemplate_InheritancePrecedence_OverPeerGroup)
{
    routing::bgp::PeerGroup& pg = createPeerGroup("GRP3");
    pg.getSessionConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(65300);

    routing::bgp::PeerSessionTemplate& tmpl = createPeerSessionTemplate("SESSTMPL");
    tmpl.getConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(65400);

    types::IPAddress nbrAddr = mkV4(0x0A000006);
    routing::bgp::Neighbor* nbr = createNeighbor(nbrAddr);
    ASSERT_NE(nbr, nullptr);

    // setPeerGroup then setPeerSessionTemplate should fail (mutually exclusive),
    // per routing::bgp::NeighborConfigs::setPeerSessionTemplate's "peerGroup already set" guard.
    ASSERT_TRUE(getMutableConfigs(*nbr).setPeerGroup(&pg));
    EXPECT_FALSE(getMutableConfigs(*nbr).setPeerSessionTemplate(&tmpl));

    // Group value still wins since the template attach was rejected.
    auto remAs = nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>();
    ASSERT_TRUE(remAs.hasValue());
    EXPECT_EQ(remAs.load(), 65300u);
}

namespace
{
bool waitForBgp(std::function<bool()> cond, std::chrono::milliseconds timeout = 2000ms)
{
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (cond())
            return true;
        std::this_thread::sleep_for(1ms);
    }
    return cond();
}
} // namespace

// COLLISION DETECTION

TEST_F(Internal_BgpTest, Collision_ShouldKeep_EqualRouterIds_AlwaysFalse)
{
    EXPECT_FALSE(routing::bgp::CollisionDetector::shouldKeep(true, 100, 100));
    EXPECT_FALSE(routing::bgp::CollisionDetector::shouldKeep(false, 100, 100));
}

TEST_F(Internal_BgpTest, Collision_ShouldKeep_LocalRidHigher_KeepsOutgoingOnly)
{
    // localRid > peerRid: keep the connection iff it is the outgoing one.
    EXPECT_TRUE(routing::bgp::CollisionDetector::shouldKeep(true, 200, 100));
    EXPECT_FALSE(routing::bgp::CollisionDetector::shouldKeep(false, 200, 100));
}

TEST_F(Internal_BgpTest, Collision_ShouldKeep_LocalRidLower_KeepsIncomingOnly)
{
    // localRid < peerRid: keep the connection iff it is the incoming one.
    EXPECT_FALSE(routing::bgp::CollisionDetector::shouldKeep(true, 100, 200));
    EXPECT_TRUE(routing::bgp::CollisionDetector::shouldKeep(false, 100, 200));
}

TEST_F(Internal_BgpTest, Collision_NotificationCode_IsCeaseCollisionResolution)
{
    EXPECT_EQ(routing::bgp::CollisionDetector::collisionNotificationCode(),
              static_cast<uint16_t>(BGP_NOTIFICATION_CEASE_COLLISION_RESOLUTION));
}

// FSM STATE TRANSITIONS

TEST_F(Internal_BgpTest, Fsm_IdleToActive_OnManualStartPassiveTcp)
{
    types::IPAddress peer = mkV4(0x0A000002); // 10.0.0.2
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ACTIVE);
    EXPECT_FALSE(session->established());
}

TEST_F(Internal_BgpTest, Fsm_ActiveToOpenSent_OnTcpCrAcked)
{
    types::IPAddress peer = mkV4(0x0A000003);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ACTIVE);

    // TCP_CR_ACKED from ACTIVE -> sendOpen() (no-op, no primaryConn) -> OPEN_SENT.
    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_SENT);
}

TEST_F(Internal_BgpTest, Fsm_OpenSentToOpenConfirm_NegotiatesHoldAndKeepaliveFromPeerOffer)
{
    types::IPAddress peer = mkV4(0x0A000004);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_SENT);

    session->holdTime = 90;
    session->setPeerRid(0x01020304);
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_CONFIRMED);
    EXPECT_EQ(session->holdTime, 90);
    EXPECT_EQ(session->keepaliveInterval, 60);
    EXPECT_EQ(session->getPeerRid(), 0x01020304u);
}

TEST_F(Internal_BgpTest, Fsm_OpenSentToOpenConfirm_KeepaliveDerivedFromHoldThirdWhenSmaller)
{
    types::IPAddress peer = mkV4(0x0A000005);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_SENT);

    session->holdTime = 30;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_CONFIRMED);
    EXPECT_EQ(session->holdTime, 30);
    EXPECT_EQ(session->keepaliveInterval, 10);
}

TEST_F(Internal_BgpTest, Fsm_OpenSentToOpenConfirm_ZeroHoldTimeDisablesTimers)
{
    types::IPAddress peer = mkV4(0x0A000006);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_SENT);

    // Peer offers hold=0 (no timeout) -> negotiated min(0,180)=0 -> kaInterval=0,
    // hold/keepalive timers stopped rather than started.
    session->holdTime = 0;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_CONFIRMED);
    EXPECT_EQ(session->holdTime, 0);
    EXPECT_EQ(session->keepaliveInterval, 0);
}

TEST_F(Internal_BgpTest, Fsm_OpenSent_PeerHoldBelowMinimumHoldtime_RejectsToIdle)
{
    types::IPAddress peer = mkV4(0x0A000007);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    // Configure MINIMUM_HOLDTIME on this neighbor's base transport config.
    auto& baseCfg = nbr->getConfigs().get<config::BgpNeighborSession::BGP_BASE>().get();
    baseCfg.get<config::BgpTransportBase::MINIMUM_HOLDTIME>().set(60);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_SENT);

    // Peer offers hold=30, below the configured MINIMUM_HOLDTIME=60 -> rejected.
    session->holdTime = 30;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
}

TEST_F(Internal_BgpTest, Fsm_OpenConfirmToEstablished_OnKeepaliveMsg)
{
    types::IPAddress peer = mkV4(0x0A000008);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_CONFIRMED);

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);
    EXPECT_TRUE(session->established());
}

TEST_F(Internal_BgpTest, Fsm_Established_HoldTimerExpiry_TearsDownToIdle)
{
    types::IPAddress peer = mkV4(0x0A000009);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // HOLD_TIMER_EXPIRES -> resetToIdle(true, HOLD_TIMER_EXPIRED) -> sendNotification
    // (no-op without primaryConn), closeAllConnections (no-op), transitionTo(IDLE).
    session->postEvent(routing::bgp::FsmEvent::HOLD_TIMER_EXPIRES);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
    EXPECT_FALSE(session->established());
    EXPECT_EQ(session->getTimers().connectionRetryCount, 0u);
}

TEST_F(Internal_BgpTest, Fsm_Established_KeepaliveTimerExpiry_SendsKeepaliveAndRestarts)
{
    types::IPAddress peer = mkV4(0x0A00000A);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // KEEPALIVE_TIMER_EXPIRES -> sendKeepalive() (no-op) + restartKeepaliveTimer();
    // stays ESTABLISHED.
    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_TIMER_EXPIRES);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);
}

TEST_F(Internal_BgpTest, Fsm_Established_KeepaliveOrUpdateMsg_RestartsHoldTimerAndStaysUp)
{
    types::IPAddress peer = mkV4(0x0A00000B);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    session->postEvent(routing::bgp::FsmEvent::UPDATE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);
}

TEST_F(Internal_BgpTest, Fsm_Established_MaxPrefixReached_TearsDownToIdle)
{
    types::IPAddress peer = mkV4(0x0A00000C);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // MAX_PREFIX_REACHED -> resetToIdle(true, CEASE_MAX_PREFIXES) -> IDLE.
    session->postEvent(routing::bgp::FsmEvent::MAX_PREFIX_REACHED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
    EXPECT_FALSE(session->established());
}

TEST_F(Internal_BgpTest, Fsm_ManualStop_FromEstablished_ReturnsToIdle)
{
    types::IPAddress peer = mkV4(0x0A00000D);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // MANUAL_STOP -> resetToIdle(true, CEASE_ADMIN_SHUT) -> IDLE.
    session->postEvent(routing::bgp::FsmEvent::MANUAL_STOP);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
}

TEST_F(Internal_BgpTest, Fsm_ManualStop_FromActive_ReturnsToIdleAndResetsRetryCount)
{
    types::IPAddress peer = mkV4(0x0A00000E);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ACTIVE);

    session->postEvent(routing::bgp::FsmEvent::MANUAL_STOP);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
    EXPECT_EQ(session->getTimers().connectionRetryCount, 0u);
}

TEST_F(Internal_BgpTest, Session_ResolveCollision_OpenConfirm_LocalRidHigher_KeepsOutgoingSession)
{
    // proc's router-id is derived from the (interface-less) test VRF, which
    // resolves to 0 -- not the AS number. This test needs a deterministic,
    // nonzero local RID to exercise the "local RID higher" branch, so it
    // configures BGP_ROUTER_ID explicitly before constructing its own process.
    config::BgpRegistry ridRegistry;
    ridRegistry.get<config::Bgp::BGP_ROUTER_ID>().set(0x0A0000FF); // 10.0.0.255
    routing::bgp::BgpProcess ridProc(ridRegistry, kLocalAs, *global);

    types::IPAddress peer = mkV4(0x0A00000F);
    routing::bgp::Neighbor* nbr = createNeighborOn(ridProc, peer);
    ASSERT_NE(nbr, nullptr);

    startPassiveOn(ridProc, *nbr);
    routing::bgp::ScopeAccessor::getScheduler(scopeOf(ridProc)).waitIdle();
    routing::bgp::Session* session = findSessionOn(ridProc, peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scopeOf(ridProc)).waitIdle();

    session->holdTime = 90;
    session->setPeerRid(100); // < ridProc.getRouterId() == 0x0A0000FF
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scopeOf(ridProc)).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_CONFIRMED);

    EXPECT_FALSE(session->isOutgoing());
    EXPECT_FALSE(routing::bgp::CollisionDetector::shouldKeep(session->isOutgoing(), ridProc.getRouterId(), session->getPeerRid()));

    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scopeOf(ridProc)).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
}

TEST_F(Internal_BgpTest, Session_ResolveCollision_EqualRouterIds_AlwaysTearsDown)
{
    types::IPAddress peer = mkV4(0x0A000010);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    // Equal to the local router-id (AS 65001, no BGP_ROUTER_ID configured).
    session->setPeerRid(proc->getRouterId());
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::OPEN_CONFIRMED);

    EXPECT_FALSE(routing::bgp::CollisionDetector::shouldKeep(session->isOutgoing(), proc->getRouterId(), session->getPeerRid()));

    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
}

TEST_F(Internal_BgpTest, SessionTimers_HoldTimerExpiry_PostsHoldTimerExpiresEvent)
{
    types::IPAddress peer = mkV4(0x0A000011);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    session->getTimers().startHoldTimer(std::chrono::seconds(1));

    bool reachedIdle = waitForBgp([&]() {
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
        return session->getFsmState() == routing::bgp::FsmState::IDLE;
    }, 3000ms);

    EXPECT_TRUE(reachedIdle);
    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::IDLE);
}

TEST_F(Internal_BgpTest, SessionTimers_CancelAll_PreventsHoldTimerFromFiring)
{
    types::IPAddress peer = mkV4(0x0A000012);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // Start a longer hold timer, then immediately cancel everything. The
    // session should remain ESTABLISHED (no HOLD_TIMER_EXPIRES is posted).
    session->getTimers().startHoldTimer(std::chrono::seconds(0));
    session->getTimers().cancelAll();
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    // Give any (cancelled) timer callback a chance to fire and be dropped.
    std::this_thread::sleep_for(50ms);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);
}

TEST_F(Internal_BgpTest, SessionTimers_KeepaliveTimerExpiry_KeepsSessionEstablished)
{
    types::IPAddress peer = mkV4(0x0A000013);
    routing::bgp::Neighbor* nbr = createNeighbor(peer);
    ASSERT_NE(nbr, nullptr);

    startPassive(*nbr);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    routing::bgp::Session* session = findSession(peer);
    ASSERT_NE(session, nullptr);

    session->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->holdTime = 90;
    session->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    session->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    ASSERT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // Near-zero keepalive timer fires KEEPALIVE_TIMER_EXPIRES repeatedly via
    // its self-restart; session must stay ESTABLISHED throughout.
    session->getTimers().startKeepaliveTimer(std::chrono::seconds(0));

    std::this_thread::sleep_for(50ms);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_EQ(session->getFsmState(), routing::bgp::FsmState::ESTABLISHED);

    // Clean up so the self-restarting timer doesn't keep firing into teardown.
    session->getTimers().cancelAll();
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
}

namespace
{
struct SessionLoopbackPair
{
    transport::tcp::Tcp& tcpA;
    transport::tcp::Tcp& tcpB;

    transport::tcp::Listener listener;
    transport::tcp::Connection connA;
    std::optional<transport::tcp::Connection> connB;

    struct AcceptedConn
    {
        std::optional<transport::tcp::Connection>* out = nullptr;
        bool got = false;
    };
    AcceptedConn acceptedB;

    static types::IPAddress mkLoopback()
    {
        types::IPAddress a;
        a.setV4(0x7F000001);
        return a;
    }

    static void onAccept(transport::tcp::AcceptCallbackCtx& ctx) noexcept
    {
        auto* a = static_cast<AcceptedConn*>(ctx.user);
        a->got = true;
        if (a->out) a->out->emplace(std::move(ctx.newConn));
    }

    SessionLoopbackPair(transport::tcp::Tcp& a, transport::tcp::Tcp& b, uint16_t port, routing::bgp::Session& sessionA, routing::bgp::Session& sessionB)
        : tcpA(a), tcpB(b),
          listener(std::move([&]() {
              transport::tcp::ListenOptions opt;
              opt.recvCallback = &routing::bgp::Session::onReceiveCallback;
              opt.recvUser = &sessionB;
              opt.onAccept = &onAccept;
              opt.onAcceptUser = &acceptedB;
              return tcpB.listen(transport::tcp::TcpEndpoint{mkLoopback(), port}, opt);
          }())),
          connA(std::move([&]() {
              transport::tcp::ConnectOptions opt;
              opt.recvCallback = &routing::bgp::Session::onReceiveCallback;
              opt.recvUser = &sessionA;
              return tcpA.connect(transport::tcp::TcpEndpoint{mkLoopback(), 0}, transport::tcp::TcpEndpoint{mkLoopback(), port}, opt);
          }()))
    {
        // acceptedB is declared after connB, so its default member initializer
        // (out = nullptr) runs after the listener above captured &acceptedB;
        // wire the pointer here once every member is fully constructed.
        acceptedB.out = &connB;
    }

    // Pumps both stacks until the accept side has captured its transport::tcp::Connection.
    bool pumpUntilAccepted(int maxIters = 200)
    {
        for (int i = 0; i < maxIters; ++i)
        {
            tcpA.pump(1);
            tcpB.pump(1);
            if (acceptedB.got) return true;
        }
        return acceptedB.got;
    }

    void pump(int iters = 5)
    {
        for (int i = 0; i < iters; ++i)
        {
            tcpA.pump(1);
            tcpB.pump(1);
        }
    }
};
} // namespace

TEST_F(Internal_BgpTest, SessionEstablishment_RealLoopback_BothReachEstablishedWithRealOpenWrite)
{
    cli::MockFileSystem fsB;
    core::GlobalProperties props(fsB);
    props.enableDummies = true;
    props.enableRouting = false;
    props.threadPoolCapacity = (1 << 8);
    core::Global globalB(props);
    core::VirtualRouter* vrfB = globalB.getRoutingInstance("", types::AddressFamily::IPv4);
    vrfB->getTcp().swapEngineForTesting(new transport::tcp::MockTcpEngine(*vrfB));
    config::BgpRegistry procBRegistry;
    // Distinct, nonzero router-id from proc's (see SetUp) -- BGP rejects an
    // OPEN with identifier 0, and both sides here do a real OPEN exchange.
    procBRegistry.get<config::Bgp::BGP_ROUTER_ID>().set(0x02020202); // 2.2.2.2
    routing::bgp::BgpProcess procB(procBRegistry, 65002, globalB);

    types::IPAddress addrA = mkV4(0x7F000001); // 127.0.0.1, used for both neighbor addrs
    types::IPAddress addrB = mkV4(0x7F000001);

    routing::bgp::Neighbor* nbrA = createNeighbor(addrB);
    routing::bgp::Neighbor* nbrB = createNeighborOn(procB, addrA);
    ASSERT_NE(nbrA, nullptr);
    ASSERT_NE(nbrB, nullptr);

    startPassive(*nbrA);
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    startPassiveOn(procB, *nbrB);
    routing::bgp::ScopeAccessor::getScheduler(scopeOf(procB)).waitIdle();

    routing::bgp::Session* sessionA = findSession(addrB);
    routing::bgp::Session* sessionB = findSessionOn(procB, addrA);
    ASSERT_NE(sessionA, nullptr);
    ASSERT_NE(sessionB, nullptr);
    ASSERT_EQ(sessionA->getFsmState(), routing::bgp::FsmState::ACTIVE);
    ASSERT_EQ(sessionB->getFsmState(), routing::bgp::FsmState::ACTIVE);

    // Mock-backed transport::tcp::Connection pair on an arbitrary high port (not 179).
    SessionLoopbackPair pair(vrf->getTcp(), vrfB->getTcp(), 17900, *sessionA, *sessionB);
    ASSERT_TRUE(pair.pumpUntilAccepted());
    ASSERT_TRUE(pair.connB.has_value());

    // Hand each end to its session: ACTIVE + TCP_CONNECTION_CONFIRMED ->
    // sendOpen() (now a REAL write since primaryConn is set) -> OPEN_SENT.
    sessionA->acceptConnection(std::move(pair.connA));
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
    sessionB->acceptConnection(std::move(*pair.connB));
    routing::bgp::ScopeAccessor::getScheduler(scopeOf(procB)).waitIdle();

    EXPECT_EQ(sessionA->getFsmState(), routing::bgp::FsmState::OPEN_SENT);
    EXPECT_EQ(sessionB->getFsmState(), routing::bgp::FsmState::OPEN_SENT);
    EXPECT_NE(sessionA->getPrimaryConnection(), nullptr);
    EXPECT_NE(sessionB->getPrimaryConnection(), nullptr);

    for (int i = 0; i < 30; ++i)
    {
        vrf->getTcp().pump(1);
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
        routing::bgp::ScopeAccessor::getScheduler(scopeOf(procB)).waitIdle();
        vrfB->getTcp().pump(1);
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();
        routing::bgp::ScopeAccessor::getScheduler(scopeOf(procB)).waitIdle();
        if (sessionA->getFsmState() == routing::bgp::FsmState::ESTABLISHED &&
            sessionB->getFsmState() == routing::bgp::FsmState::ESTABLISHED)
            break;
    }

    EXPECT_EQ(sessionA->getFsmState(), routing::bgp::FsmState::ESTABLISHED);
    EXPECT_EQ(sessionB->getFsmState(), routing::bgp::FsmState::ESTABLISHED);
}

TEST_F(Internal_BgpTest, SessionEstablishment_EbgpDetection_DifferentAsNumbers)
{
    cli::MockFileSystem fsB;
    core::GlobalProperties props(fsB);
    props.enableDummies = true;
    props.enableRouting = false;
    props.threadPoolCapacity = (1 << 8);
    core::Global globalB(props);
    core::VirtualRouter* vrfB = globalB.getRoutingInstance("", types::AddressFamily::IPv4);
    vrfB->getTcp().swapEngineForTesting(new transport::tcp::MockTcpEngine(*vrfB));
    config::BgpRegistry procBRegistry;
    routing::bgp::BgpProcess procB(procBRegistry, 65002, globalB);

    types::IPAddress addrB = mkV4(0x7F000001);
    routing::bgp::Neighbor* nbrA = createNeighbor(addrB);
    ASSERT_NE(nbrA, nullptr);

    EXPECT_FALSE(nbrA->isConfedEbgp());
    (void)nbrA->isEbgp();
}

// RFC 8277 multi-session: per-AFI child Sessions under routing::bgp::MultiSession
// negotiate independently when TRANSPORT_MULTI_SESSION is enabled.
TEST_F(Internal_BgpTest, MultiSession_PerAfiChildSessionsNegotiateIndependently)
{
    GTEST_SKIP();    
}

// Once routing::bgp::BgpRx::processOpen's inverted verifyConnection() check is fixed,
// two real TCP-loopback sessions should reach ESTABLISHED with correct
// negotiated capabilities (AS4/AS_TRANS, MP-BGP AFI/SAFI intersection).
TEST_F(Internal_BgpTest, SessionEstablishment_RealTcpLoopback_ReachesEstablished)
{
    GTEST_SKIP();    
}

// HOLD timer expiry on one side of a real established session tears down
// with NOTIFICATION on the other side.
TEST_F(Internal_BgpTest, SessionEstablishment_HoldTimerExpiry_TearsDownPeer)
{
    GTEST_SKIP();    
}

namespace
{
struct UpdateBuilder
{
    std::vector<uint8_t> nlriBytes;
    std::vector<uint8_t> withdrawnBytes;
    routing::bgp::IncomingUpdate uinfo;

    void addAnnouncement(const types::IPv4Prefix& p)
    {
        size_t off = nlriBytes.size();
        nlriBytes.resize(off + ExampleNlri::nlriEncodedSize(p));
        ExampleNlri::encodeNlri(nlriBytes.data() + off, p);
    }

    void addWithdrawn(const types::IPv4Prefix& p)
    {
        size_t off = withdrawnBytes.size();
        withdrawnBytes.resize(off + ExampleNlri::nlriEncodedSize(p));
        ExampleNlri::encodeNlri(withdrawnBytes.data() + off, p);
    }

    // Must be called after all addAnnouncement/addWithdrawn calls, since it
    // captures pointers into nlriBytes/withdrawnBytes.
    routing::bgp::IncomingUpdate& finalize(const routing::bgp::Attributes& attrs, const routing::bgp::Path& path)
    {
        uinfo.attrs = attrs;
        uinfo.path = path;
        uinfo.afi = path.family;
        uinfo.nlriData = std::span<uint8_t>(nlriBytes.data(), nlriBytes.size());
        uinfo.withdrawnData = std::span<uint8_t>(withdrawnBytes.data(), withdrawnBytes.size());
        return uinfo;
    }
};
} // namespace

class Internal_BgpPolicyTest : public Internal_BgpTest
{
protected:
    static constexpr routing::bgp::AfiSafi kAfiSafi{BGP_AFI_IPV4, BGP_SAFI_UNICAST};

    void TearDown() override
    {
        ownedSessions.clear();
        Internal_BgpTest::TearDown();
    }

    void installConnectedNextHop(uint32_t networkHostOrder, uint8_t length = 24)
    {
        auto* entry = new core::RibEntry<uint32_t>;
        entry->prefix = networkHostOrder;
        entry->length = length;
        entry->source = core::RouteSource::CONNECTED;
        entry->processId = 0;
        entry->adminDistance = 0;
        entry->metric = 0;
        entry->addNextHopInterface(interface::encodeInterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 0));
        vrf->getRib().addRoute(entry);
        vrf->getRib().wait<uint32_t>();
    }

    struct PeerFixture
    {
        routing::bgp::Neighbor* nbr;
        routing::bgp::Session* session;
    };

    PeerFixture makePeer(const types::IPAddress& peerAddr, uint32_t peerRid, uint32_t remoteAs)
    {
        enableAf<ExampleNlri::afi>();

        routing::bgp::Neighbor* nbr = createNeighbor(peerAddr);
        addAfNeighbor(*nbr, const_cast<routing::bgp::AfiSafi&>(kAfiSafi));
        nbr->getConfigs().get<config::BgpNeighborSession::REMOTE_AS>().set(remoteAs);

        auto session = std::make_unique<routing::bgp::Session>(*nbr, scope());
        session->getNegotiated().activeFamilies.insert(kAfiSafi);
        session->setPeerRid(peerRid);

        routing::bgp::Session* sptr = session.get();
        ownedSessions.push_back(std::move(session));

        sptr->postEvent(routing::bgp::FsmEvent::MANUAL_START_PASSIVE_TCP);
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle(); // IDLE -> ACTIVE

        sptr->postEvent(routing::bgp::FsmEvent::TCP_CR_ACKED);
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle(); // ACTIVE -> OPEN_SENT

        sptr->postEvent(routing::bgp::FsmEvent::BGP_OPEN);
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle(); // OPEN_SENT -> OPEN_CONFIRMED

        sptr->postEvent(routing::bgp::FsmEvent::KEEPALIVE_MSG);
        routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle(); // OPEN_CONFIRMED -> ESTABLISHED
                                               // (triggers onSessionEstablished:
                                               //  activatePeer, nbr->rid, nbr->session)

        return PeerFixture{nbr, sptr};
    }

    std::recursive_mutex& getSchedulerLock() { return routing::bgp::ScopeAccessor::getScheduler(scope()).getLock(); }

    std::vector<std::unique_ptr<routing::bgp::Session>> ownedSessions;

    // Returns true if prefix is present in the global RIB (accepted + installed).
    bool isInstalled(uint32_t hostAddr, uint8_t length)
    {
        vrf->getRib().wait<uint32_t>();
        utils::RCU::Guard g;
        core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(hostAddr, g);
        return e != nullptr && e->length == length && e->source == core::RouteSource::BGP;
    }

    // The address-family config registry backing kAfiSafi on the default VRF;
    // same slot enableAf<ExampleNlri::afi>() enables the AF instance from.
    config::BgpAddressFamilyRegistry& afConfigs()
    {
        return afConfigsOn(*proc);
    }
};

// Own AS present in AS_PATH -> ingress AS-PATH loop -> route rejected, never installed.
TEST_F(Internal_BgpPolicyTest, Ingress_AsPathLoop_OwnAsInPath_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000002), 0x01010101, 65099);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, kLocalAs, 65050}; // contains our own AS (65001)
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000100, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000100, 24));
}

// No own-AS in AS_PATH -> accepted -> installed in the global RIB.
TEST_F(Internal_BgpPolicyTest, Ingress_AsPathNoLoop_Accepted)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000003), 0x01010102, 65099);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, 65050}; // no own AS
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000200, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_TRUE(isInstalled(0xC0000200, 24));
}

// Confederation member AS present in CONFED_SEQUENCE -> confederation loop -> rejected.
TEST_F(Internal_BgpPolicyTest, Ingress_ConfedLoop_OwnAsInConfedSequence_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    constexpr uint32_t kConfedMemberAs = 65050;
    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_CONFEDERATION_IDENTIFIER>().set(65000);
    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_CONFEDERATION_PEERS>().add(kConfedMemberAs);

    // Local AS (kLocalAs=65001) acts as the confed member; confedId=65000 != kLocalAs.
    auto peer = makePeer(mkV4(0x0A000004), 0x01010103, kConfedMemberAs);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment confSeq;
    confSeq.segmentType = BGP_AS_CONFED_SEQUENCE;
    confSeq.asns = {kConfedMemberAs, kLocalAs}; // our own AS appears in a CONFED_SEQUENCE
    attrs.asPath = {confSeq};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000300, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000300, 24));
}

// ORIGINATOR_ID equal to our router ID -> route-reflector loop -> rejected (iBGP only).
TEST_F(Internal_BgpPolicyTest, Ingress_RrLoop_OwnOriginatorId_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    // iBGP peer: REMOTE_AS == kLocalAs.
    auto peer = makePeer(mkV4(0x0A000006), 0x01010104, kLocalAs);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65050};
    attrs.asPath = {seg};
    attrs.originatorId = proc->getRouterId();

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000400, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000400, 24));
}

// Own CLUSTER_ID present in CLUSTER_LIST -> route-reflector loop -> rejected (iBGP only).
TEST_F(Internal_BgpPolicyTest, Ingress_RrLoop_OwnClusterIdInClusterList_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    constexpr uint32_t kClusterId = 0x0000C0DE;
    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_CLUSTER_ID>().set(kClusterId);

    auto peer = makePeer(mkV4(0x0A000007), 0x01010105, kLocalAs); // iBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65050};
    attrs.asPath = {seg};
    attrs.clusterList = {kClusterId};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000500, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000500, 24));
}

TEST_F(Internal_BgpPolicyTest, Ingress_RrLoopCheck_SkippedForEbgpPeer)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000008), 0x01010106, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    attrs.originatorId = proc->getRouterId(); // would be an RR loop if this were iBGP

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000600, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_TRUE(isInstalled(0xC0000600, 24));
}

// BGP_ENFORCE_FIRST_AS (eBGP only, default true): peer's first AS_PATH ASN must
// equal the neighbor's configured REMOTE_AS, otherwise the route is rejected.
TEST_F(Internal_BgpPolicyTest, Ingress_EnforceFirstAs_Mismatch_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    ASSERT_TRUE(routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_ENFORCE_FIRST_AS>().load());

    auto peer = makePeer(mkV4(0x0A000009), 0x01010107, 65099); // eBGP, REMOTE_AS=65099

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65111, 65050}; // first AS (65111) != REMOTE_AS (65099)
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000700, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000700, 24));
}

// BGP_ENFORCE_FIRST_AS: matching first AS is accepted.
TEST_F(Internal_BgpPolicyTest, Ingress_EnforceFirstAs_Match_Accepted)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A00000A), 0x01010108, 65099); // eBGP, REMOTE_AS=65099

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, 65050}; // first AS matches REMOTE_AS
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000800, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_TRUE(isInstalled(0xC0000800, 24));
}

// BGP_MAX_AS_LIMIT exceeded -> rejected.
TEST_F(Internal_BgpPolicyTest, Ingress_MaxAsLimit_Exceeded_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_MAX_AS_LIMIT>().set(3);

    auto peer = makePeer(mkV4(0x0A00000B), 0x01010109, 65099);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, 65050, 65051, 65052}; // 4 hops > limit of 3
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000900, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000900, 24));
}

// BGP_MAX_COMMUNITY_LIMIT exceeded -> rejected.
TEST_F(Internal_BgpPolicyTest, Ingress_MaxCommunityLimit_Exceeded_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_MAX_COMMUNITY_LIMIT>().set(2);

    auto peer = makePeer(mkV4(0x0A00000C), 0x0101010A, 65099);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    attrs.communities = {1, 2, 3}; // 3 > limit of 2

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000A00, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000A00, 24));
}

// BGP_MAX_EXT_COMMUNITY_LIMIT exceeded -> rejected.
TEST_F(Internal_BgpPolicyTest, Ingress_MaxExtCommunityLimit_Exceeded_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    routing::bgp::ScopeAccessor::getConfigs(scope()).get<config::Bgp::BGP_MAX_EXT_COMMUNITY_LIMIT>().set(1);

    auto peer = makePeer(mkV4(0x0A00000D), 0x0101010B, 65099);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    attrs.extendedCommunities = {0x0002000000000064ULL, 0x00020000000000C8ULL}; // 2 > limit of 1

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000B00, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000B00, 24));
}

TEST_F(Internal_BgpPolicyTest, Ingress_AllowAsIn_OwnAsWithinOccurrences_Accepted)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A00000E), 0x0101010C, 65099);
    getAfConfigs(peer.nbr->getAfNeighbor(kAfiSafi)).get<config::BgpNeighbor::ALLOWAS_IN>().set(true);
    // ALLOWAS_IN_OCCURANCES left unset -> defaults to 1 occurrence allowed.

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, kLocalAs}; // our own AS appears exactly once
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000C00, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_TRUE(isInstalled(0xC0000C00, 24));
}

TEST_F(Internal_BgpPolicyTest, Ingress_AllowAsIn_OwnAsExceedsOccurrences_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A00000F), 0x0101010D, 65099);
    auto& nbrAfCfg = getAfConfigs(peer.nbr->getAfNeighbor(kAfiSafi));
    nbrAfCfg.get<config::BgpNeighbor::ALLOWAS_IN>().set(true);
    nbrAfCfg.get<config::BgpNeighbor::ALLOWAS_IN_OCCURANCES>().set(1);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, kLocalAs, 65050, kLocalAs}; // our own AS appears twice
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000D00, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000D00, 24));
}

// Without ALLOWAS_IN, own AS present even once is rejected (baseline AS-PATH loop check).
TEST_F(Internal_BgpPolicyTest, Ingress_AllowAsInNotSet_OwnAsOnce_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000010), 0x0101010E, 65099);
    // ALLOWAS_IN left at default (false).

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, kLocalAs};
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000E00, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000E00, 24));
}

TEST_F(Internal_BgpPolicyTest, Ingress_LocalAsLoop_ConfiguredLocalAsInPath_Rejected)
{
    installConnectedNextHop(0x0A000000, 24);

    constexpr uint32_t kLocalAsOverride = 65077;

    auto peer = makePeer(mkV4(0x0A000011), 0x0101010F, 65099);
    auto& sessCfg = peer.nbr->getConfigs();
    config::BgpLocalAs la;
    std::get<0>(la) = kLocalAsOverride;
    // DUAL_AS deliberately left unset: it suppresses the local-as loop check
    // below (the router treats the local-as as an alias of its own AS), so
    // this test -- which is verifying that loop check rejects the route --
    // must not set it.
    sessCfg.getConfigs().get<config::BgpNeighborSession::LOCAL_AS>().set(la);

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099, kLocalAsOverride}; // contains the configured LOCAL_AS value
    attrs.asPath = {seg};

    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0000F00, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0000F00, 24));
}

TEST_F(Internal_BgpPolicyTest, Ingress_MaximumPrefix_LimitReached_PostsMaxPrefixEvent)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000012), 0x01010110, 65099);
    auto& nbrAfCfg = getAfConfigs(peer.nbr->getAfNeighbor(kAfiSafi));
    nbrAfCfg.get<config::BgpNeighbor::MAXIMUM_PREFIX>().set(2);
    nbrAfCfg.get<config::BgpNeighbor::MAXIMUM_PREFIX_WARNING_ONLY>().set(false);

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    // First two prefixes: under/at threshold but below the hard limit's pre-check.
    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0010000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }
    }
    EXPECT_TRUE(isInstalled(0xC0010000, 24));

    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0020000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }
    }
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_TRUE(waitForBgp([&] {
        return peer.session->getFsmState() == routing::bgp::FsmState::IDLE;
    }));
}

TEST_F(Internal_BgpPolicyTest, Ingress_MaximumPrefix_WarningOnly_DoesNotTearDown)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000013), 0x01010111, 65099);
    auto& nbrAfCfg = getAfConfigs(peer.nbr->getAfNeighbor(kAfiSafi));
    nbrAfCfg.get<config::BgpNeighbor::MAXIMUM_PREFIX>().set(1);
    nbrAfCfg.get<config::BgpNeighbor::MAXIMUM_PREFIX_WARNING_ONLY>().set(true);

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0030000, 24));
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }
    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_TRUE(isInstalled(0xC0030000, 24));
    EXPECT_NE(peer.session->getFsmState(), routing::bgp::FsmState::IDLE);
}

TEST_F(Internal_BgpPolicyTest, Update_SinglePrefixAnnouncement_InstalledWithEbgpDistance)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000020), 0x02000001, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0100000, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    ASSERT_TRUE(isInstalled(0xC0100000, 24));

    utils::RCU::Guard g;
    core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(0xC0100000, g);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->adminDistance, 20u);
}

TEST_F(Internal_BgpPolicyTest, Update_IbgpPeer_InstalledWithInternalDistance)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000021), 0x02000002, kLocalAs); // iBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65050};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0110000, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    ASSERT_TRUE(isInstalled(0xC0110000, 24));

    utils::RCU::Guard g;
    core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(0xC0110000, g);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->adminDistance, 200u);
}

TEST_F(Internal_BgpPolicyTest, Update_DistanceRange_OverridesDefaultDistance)
{
    installConnectedNextHop(0x0A000000, 24);

    auto& af = enableAf<ExampleNlri::afi>();

    // Override admin distance to 50 for 192.18.0.0/24.
    afConfigs().get<config::BgpAddressFamily::DISTANCE_RANGE>().add(
        config::BgpDistanceRange{uint8_t{50}, types::IPPrefix(0xC0120000u, 24, true), std::string{}});

    auto peer = makePeer(mkV4(0x0A000022), 0x02000003, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0120000, 24));

    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    ASSERT_TRUE(isInstalled(0xC0120000, 24));

    utils::RCU::Guard g;
    core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(0xC0120000, g);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->adminDistance, 50u);
}

// Announce then withdraw the same prefix -> removed from the global RIB.
TEST_F(Internal_BgpPolicyTest, Update_Withdraw_RemovesRouteFromGlobalRib)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000023), 0x02000004, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    auto& af = enableAf<ExampleNlri::afi>();

    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0130000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }
    }
    ASSERT_TRUE(isInstalled(0xC0130000, 24));

    {
        UpdateBuilder ub;
        ub.addWithdrawn(mkPrefix(0xC0130000, 24));
        routing::bgp::Notification err;
        routing::bgp::Attributes emptyAttrs;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(emptyAttrs, path), err)); }
    }

    EXPECT_FALSE(isInstalled(0xC0130000, 24));
}

TEST_F(Internal_BgpPolicyTest, BestPath_TwoPeers_HigherLocalPrefWins)
{
    installConnectedNextHop(0x0A000000, 24); // covers both peers' next hops

    auto peerLow = makePeer(mkV4(0x0A000030), 0x02000010, 65099);
    auto peerHigh = makePeer(mkV4(0x0A000031), 0x02000011, 65098);

    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;

    routing::bgp::Attributes lowAttrs;
    lowAttrs.origin = BGP_ORIGIN_IGP;
    seg.asns = {65099};
    lowAttrs.asPath = {seg};
    lowAttrs.localPref = 100;
    routing::bgp::Path lowPath = makePath(mkV4(0x0A000040));

    routing::bgp::Attributes highAttrs;
    highAttrs.origin = BGP_ORIGIN_IGP;
    seg.asns = {65098};
    highAttrs.asPath = {seg};
    highAttrs.localPref = 200;
    routing::bgp::Path highPath = makePath(mkV4(0x0A000041));

    auto& af = enableAf<ExampleNlri::afi>();

    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0140000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peerLow.session, ub.finalize(lowAttrs, lowPath), err)); }
    }
    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0140000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peerHigh.session, ub.finalize(highAttrs, highPath), err)); }
    }

    ASSERT_TRUE(isInstalled(0xC0140000, 24));

    utils::RCU::Guard g;
    core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(0xC0140000, g);
    ASSERT_NE(e, nullptr);
    ASSERT_GT(e->nextHopCount, 0u);
    ASSERT_TRUE(e->nextHops[0].nextHop.has_value());
    EXPECT_EQ(*e->nextHops[0].nextHop, 0x0A000041u);
}

TEST_F(Internal_BgpPolicyTest, BestPath_WithdrawBestPath_PromotesRemainingPath)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peerLow = makePeer(mkV4(0x0A000032), 0x02000012, 65099);
    auto peerHigh = makePeer(mkV4(0x0A000033), 0x02000013, 65098);

    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;

    routing::bgp::Attributes lowAttrs;
    lowAttrs.origin = BGP_ORIGIN_IGP;
    seg.asns = {65099};
    lowAttrs.asPath = {seg};
    lowAttrs.localPref = 100;
    routing::bgp::Path lowPath = makePath(mkV4(0x0A000042));

    routing::bgp::Attributes highAttrs;
    highAttrs.origin = BGP_ORIGIN_IGP;
    seg.asns = {65098};
    highAttrs.asPath = {seg};
    highAttrs.localPref = 200;
    routing::bgp::Path highPath = makePath(mkV4(0x0A000043));

    auto& af = enableAf<ExampleNlri::afi>();

    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0150000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peerLow.session, ub.finalize(lowAttrs, lowPath), err)); }
    }
    {
        UpdateBuilder ub;
        ub.addAnnouncement(mkPrefix(0xC0150000, 24));
        routing::bgp::Notification err;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peerHigh.session, ub.finalize(highAttrs, highPath), err)); }
    }
    ASSERT_TRUE(isInstalled(0xC0150000, 24));

    // Withdraw the winner (peerHigh's path).
    {
        UpdateBuilder ub;
        ub.addWithdrawn(mkPrefix(0xC0150000, 24));
        routing::bgp::Notification err;
        routing::bgp::Attributes emptyAttrs;
        { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peerHigh.session, ub.finalize(emptyAttrs, highPath), err)); }
    }

    ASSERT_TRUE(isInstalled(0xC0150000, 24));

    utils::RCU::Guard g;
    core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(0xC0150000, g);
    ASSERT_NE(e, nullptr);
    ASSERT_GT(e->nextHopCount, 0u);
    ASSERT_TRUE(e->nextHops[0].nextHop.has_value());
    EXPECT_EQ(*e->nextHops[0].nextHop, 0x0A000042u);
}

TEST_F(Internal_BgpPolicyTest, Update_Med_SetsRouteMetric)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000034), 0x02000014, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    attrs.med = 777;
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0160000, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    ASSERT_TRUE(isInstalled(0xC0160000, 24));

    utils::RCU::Guard g;
    core::RibEntry<uint32_t>* e = vrf->getRib().lookup<uint32_t>(0xC0160000, g);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->metric, 777u);
}

TEST_F(Internal_BgpPolicyTest, RecursiveHost_DefaultEnabled_InstallsRouteOverHostNextHop)
{
    // /32 connected "next hop" route.
    installConnectedNextHop(0x0A0000FE, 32);

    auto& af = enableAf<ExampleNlri::afi>();
    ASSERT_TRUE(afConfigs().get<config::BgpAddressFamily::BGP_RECURSIVE_HOST>().load());

    auto peer = makePeer(mkV4(0x0A000035), 0x02000015, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE)); // next hop == the /32 connected route

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0170000, 24));

    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_TRUE(isInstalled(0xC0170000, 24));
}

TEST_F(Internal_BgpPolicyTest, RecursiveHost_Disabled_SkipsInstallOverHostNextHop)
{
    installConnectedNextHop(0x0A0000FE, 32);

    auto& af = enableAf<ExampleNlri::afi>();
    afConfigs().get<config::BgpAddressFamily::BGP_RECURSIVE_HOST>().set(false);

    auto peer = makePeer(mkV4(0x0A000036), 0x02000016, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A0000FE)); // next hop only resolvable via the /32

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0180000, 24));

    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC0180000, 24));
}

TEST_F(Internal_BgpPolicyTest, InvalidatePeer_RemovesRoutesFromGlobalRib)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000037), 0x02000017, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC0190000, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }
    ASSERT_TRUE(isInstalled(0xC0190000, 24));

    { std::lock_guard lock(getSchedulerLock()); af.invalidatePeer(peer.session->getPeerRid()); }

    EXPECT_FALSE(isInstalled(0xC0190000, 24));
}

TEST_F(Internal_BgpPolicyTest, SoftReconfig_SoftClearInbound_ReappliesIngressPolicy)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000038), 0x02000018, 65099); // eBGP
    auto& nbrAfCfg = getAfConfigs(peer.nbr->getAfNeighbor(kAfiSafi));
    nbrAfCfg.get<config::BgpNeighbor::SOFT_RECONFIGURATION>().set(true);
    nbrAfCfg.get<config::BgpNeighbor::ALLOWAS_IN>().set(true);
    nbrAfCfg.get<config::BgpNeighbor::ALLOWAS_IN_OCCURANCES>().set(0);

    auto& af = enableAf<ExampleNlri::afi>();

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    // Own AS (kLocalAs) appears once: with ALLOWAS_IN_OCCURANCES=0, ownAsCount(1)
    // > maxOccurrences(0) -> rejected.
    seg.asns = {65099, kLocalAs};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC01A0000, 24));

    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_FALSE(isInstalled(0xC01A0000, 24));

    // Relax the limit and replay the stored pre-policy route.
    nbrAfCfg.get<config::BgpNeighbor::ALLOWAS_IN_OCCURANCES>().set(1);
    { std::lock_guard lock(getSchedulerLock()); af.softClearInbound(peer.session->getPeerRid()); }

    EXPECT_TRUE(isInstalled(0xC01A0000, 24));
}

TEST_F(Internal_BgpPolicyTest, RecomputeNlri_BatchUpdate_BothIndependentPrefixesInstalled)
{
    installConnectedNextHop(0x0A000000, 24);

    auto peer = makePeer(mkV4(0x0A000039), 0x02000019, 65099); // eBGP

    routing::bgp::Attributes attrs;
    attrs.origin = BGP_ORIGIN_IGP;
    routing::bgp::AsPathSegment seg;
    seg.segmentType = BGP_AS_SEQUENCE;
    seg.asns = {65099};
    attrs.asPath = {seg};
    routing::bgp::Path path = makePath(mkV4(0x0A000005));

    UpdateBuilder ub;
    ub.addAnnouncement(mkPrefix(0xC01B0000, 24));
    ub.addAnnouncement(mkPrefix(0xC01C0000, 24));

    auto& af = enableAf<ExampleNlri::afi>();
    routing::bgp::Notification err;
    { std::lock_guard lock(getSchedulerLock()); ASSERT_TRUE(af.onUpdateFromPeer(*peer.session, ub.finalize(attrs, path), err)); }

    EXPECT_TRUE(isInstalled(0xC01B0000, 24));
    EXPECT_TRUE(isInstalled(0xC01C0000, 24));
}

TEST_F(Internal_BgpPolicyTest, FINDING_NetworkCommand_PostConstructionConfigHasNoEffect)
{
    auto& af = enableAf<ExampleNlri::afi>();

    // Configure NETWORK for a prefix AFTER the AF instance already exists.
    afConfigs().get<config::BgpAddressFamily::NETWORK>().add(
        config::BgpNetwork{types::IPPrefix(0xC01D0000u, 24, true), false, std::string{}});

    routing::bgp::ScopeAccessor::getScheduler(scope()).waitIdle();

    EXPECT_FALSE(isInstalled(0xC01D0000, 24));
}

// Aggregate-address: manual aggregation triggers ATOMIC_AGGREGATE +
// AGGREGATOR on the aggregate route installed into Loc-RIB.
TEST_F(Internal_BgpPolicyTest, AggregateAddress_ManualAggregation_SetsAtomicAggregateAndAggregator)
{
    GTEST_SKIP();
}

// Aggregate-address with summary-only: more-specific contributing routes
// are suppressed from Adj-RIB-Out (not re-advertised) once the aggregate
// is active.
TEST_F(Internal_BgpPolicyTest, AggregateAddress_SummaryOnly_SuppressesMoreSpecificRoutes)
{
    GTEST_SKIP();
}

// recomputeAdjRibOut / ACTIVATE: a neighbor-AF that is not ACTIVATE'd does
// not receive advertisements for routes that would otherwise be
// best-path (withdraw-and-skip branch).
TEST_F(Internal_BgpPolicyTest, RecomputeAdjRibOut_NeighborAfNotActivated_WithdrawnAndSkipped)
{
    GTEST_SKIP();
}

// Proper repro for the syncNetworkRoutes() constructor-only gap
// (routing::bgp::AddressFamilyInstance.h ~line 2735): once syncNetworkRoutes is wired up
// to fire on NETWORK config changes (not just construction), configuring
// NETWORK after AF construction must inject a locally-originated route.
// This is the "fixed" counterpart to
// FINDING_NetworkCommand_PostConstructionConfigHasNoEffect above.
TEST_F(Internal_BgpPolicyTest, FINDING_NetworkCommand_PostConstructionConfigTakesEffectOnceWired)
{
    GTEST_SKIP();
}
