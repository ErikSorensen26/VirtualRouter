// CliNegateTest.cpp

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include <unistd.h>

#include <Global.h>
#include <RCU.hpp>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <cli/session/CliUtils.h>
#include <command/Manager.h>
#include <http/rest/RestConsole.hpp>
#include <registry/config/global/GlobalRegistry.h>
#include <registry/config/global/VrfRegistry.h>
#include <registry/config/interface/InterfaceRegistry.h>
#include <registry/config/router/EigrpRegistry.h>
#include <registry/config/router/OspfInterfaceRegistry.h>
#include <registry/config/router/OspfRegistry.h>

#include "mocks/MockFileSystem.hpp"

namespace
{
// The field's value, or 0 when it has none: load() asserts on an empty optional, which would end the whole run.
template <typename Field>
unsigned valueOf(Field field) { return field.hasValue() ? static_cast<unsigned>(field.load()) : 0u; }
}

// Types real lines through the real grammar: repeated options, what `no` removes and what it only resets.
class Internal_CliNegateTest : public ::testing::Test
{
protected:
    static testing::NiceMock<cli::MockFileSystem>* fs;
    static std::string bin;

    command::Manager* commands = nullptr;
    core::Global* global = nullptr;
    rest::RestConsole console;
    cli::CliSession* session = nullptr;
    std::string said; // What the last line printed.

    static void SetUpTestSuite()
    {
        utils::RCU::registerThread();
        fs = new testing::NiceMock<cli::MockFileSystem>();
        bin = (std::filesystem::temp_directory_path() / ("cli-negate-test-" + std::to_string(::getpid()) + ".bin")).string();
    }

    static void TearDownTestSuite()
    {
        delete fs;
        std::error_code ec;
        std::filesystem::remove(bin, ec);
        utils::RCU::unregisterThread();
    }

    void SetUp() override
    {
        commands = new command::Manager(COMMAND_TREE, SHOW_FORMATS, bin);

        core::GlobalProperties props(*fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);
        props.tree = &commands->tree();
        props.formats = &commands->formats();
        global = new core::Global(props);

        session = global->engine->createHeadlessSession(console);
        run("enable");
        run("configure terminal");
    }

    void TearDown() override
    {
        global->engine->destroySession(session);
        delete global;
        delete commands;
    }

    bool run(const std::string& line)
    {
        const bool ok = session->run(line);
        said = console.take();
        return ok;
    }

    config::OspfRegistry* ospf()
    {
        auto vrfs = global->getConfigs().get<&config::GlobalRegistry::VRF_CONFIGS>();
        auto vrf = vrfs.find(DEFAULT_VRF);
        if (vrf == vrfs.end()) return nullptr;

        auto processes = vrf->second->get<&config::VrfRegistry::ROUTER_OSPF>();
        auto process = processes.find(1);
        return process == processes.end() ? nullptr : process->second;
    }

    config::OspfAreaRegistry* area(uint32_t id)
    {
        config::OspfRegistry* process = ospf();
        if (!process) return nullptr;

        auto areas = process->get<&config::OspfRegistry::AREA_CONFIGS>();
        auto found = areas.find(id);
        return found == areas.end() ? nullptr : found->second;
    }

    // The virtual link to 1.1.1.1 through area 1.
    config::OspfVirtualLinkRegistry* link()
    {
        config::OspfAreaRegistry* transit = area(1);
        if (!transit) return nullptr;

        auto links = transit->get<&config::OspfAreaRegistry::VIRTUAL_LINKS>();
        auto found = links.find(0x01010101u);
        return found == links.end() ? nullptr : found->second;
    }

    config::OspfGlobalInterfaceBaseRegistry& linkTimers()
    {
        return link()->get<&config::OspfVirtualLinkRegistry::GLOBAL_BASE>().get();
    }

    bool hasHello() { return linkTimers().get<&config::OspfGlobalInterfaceBaseRegistry::HELLO_INTERVAL>().hasValue(); }
    bool hasDead() { return linkTimers().get<&config::OspfGlobalInterfaceBaseRegistry::DEAD_INTERVAL>().hasValue(); }
    unsigned hello() { return valueOf(linkTimers().get<&config::OspfGlobalInterfaceBaseRegistry::HELLO_INTERVAL>()); }
    unsigned dead() { return valueOf(linkTimers().get<&config::OspfGlobalInterfaceBaseRegistry::DEAD_INTERVAL>()); }

    config::InterfaceRegistry* gigabit()
    {
        interface::InterfaceKey key;
        if (!cli::utils::extractInterfaceId("GigabitEthernet", "1", key)) return nullptr;

        auto interfaces = global->getConfigs().get<&config::GlobalRegistry::INTERFACE>();
        auto found = interfaces.find(key);
        return found == interfaces.end() ? nullptr : found->second;
    }
};

testing::NiceMock<cli::MockFileSystem>* Internal_CliNegateTest::fs = nullptr;
std::string Internal_CliNegateTest::bin;

#define ACCEPTS(line) ASSERT_TRUE(run(line)) << "refused: " << line << said

// REPEATED OPTIONS

TEST_F(Internal_CliNegateTest, VirtualLinkAloneCreatesTheLink)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1");

    ASSERT_NE(link(), nullptr);
    EXPECT_FALSE(hasHello());
    EXPECT_FALSE(hasDead());
}

TEST_F(Internal_CliNegateTest, OneLineTakesBothIntervals)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1 hello-interval 11 dead-interval 44");

    ASSERT_NE(link(), nullptr);
    EXPECT_EQ(hello(), 11u);
    EXPECT_EQ(dead(), 44u);
}

TEST_F(Internal_CliNegateTest, OneLineTakesTheIntervalsInEitherOrder)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1 dead-interval 44 hello-interval 11");

    ASSERT_NE(link(), nullptr);
    EXPECT_EQ(hello(), 11u);
    EXPECT_EQ(dead(), 44u);
}

TEST_F(Internal_CliNegateTest, AnUnsavedOptionDoesNotStopTheOnesAroundIt)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1 hello-interval 11 retransmit-interval 7 dead-interval 44");

    ASSERT_NE(link(), nullptr);
    EXPECT_EQ(hello(), 11u);
    EXPECT_EQ(dead(), 44u);
}

TEST_F(Internal_CliNegateTest, ASpentOptionIsNotTakenTwice)
{
    ACCEPTS("router ospf 1");

    EXPECT_FALSE(run("area 1 virtual-link 1.1.1.1 hello-interval 11 hello-interval 12"));
}

TEST_F(Internal_CliNegateTest, IntervalsAboveTheRouterRangeAreRefused)
{
    ACCEPTS("router ospf 1");

    EXPECT_FALSE(run("area 1 virtual-link 1.1.1.1 hello-interval 8193"));
}

// AN ENTRY'S KEY IS ITS OWN WORD

TEST_F(Internal_CliNegateTest, AnOptionsValueDoesNotReplaceTheLinksRouterId)
{
    ACCEPTS("router ospf 1");

    ACCEPTS("area 1 virtual-link 1.1.1.1 retransmit-interval 7");

    ASSERT_NE(area(1), nullptr);
    EXPECT_NE(link(), nullptr);
    EXPECT_EQ(area(1)->get<&config::OspfAreaRegistry::VIRTUAL_LINKS>().get().size(), 1u);
}

TEST_F(Internal_CliNegateTest, ALaterValueDoesNotReplaceTheAreaId)
{
    ACCEPTS("router ospf 1");

    ACCEPTS("area 5 sham-link 10.0.0.1 10.0.0.2");

    ASSERT_NE(ospf(), nullptr);
    EXPECT_NE(area(5), nullptr);
    EXPECT_EQ(ospf()->get<&config::OspfRegistry::AREA_CONFIGS>().get().size(), 1u);
}

// WHAT `no` REMOVES

TEST_F(Internal_CliNegateTest, NoVirtualLinkRemovesOnlyTheLink)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 default-cost 5");
    ACCEPTS("area 1 virtual-link 1.1.1.1");

    ACCEPTS("no area 1 virtual-link 1.1.1.1");

    EXPECT_EQ(link(), nullptr);
    ASSERT_NE(area(1), nullptr);
    EXPECT_EQ(valueOf(area(1)->get<&config::OspfAreaRegistry::DEFAULT_COST>()), 5u);
}

TEST_F(Internal_CliNegateTest, NoWithAnUnsavedOptionKeepsTheLink)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1 hello-interval 11");

    for (const char* option : {"authentication", "authentication-key", "message-digest-key 1",
                               "retransmit-interval", "topology disable", "transmit-delay", "ttl-security"})
    {
        const std::string line = std::string("no area 1 virtual-link 1.1.1.1 ") + option;
        ACCEPTS(line);
        ASSERT_NE(link(), nullptr) << line;
        EXPECT_EQ(hello(), 11u) << line;
    }
}

TEST_F(Internal_CliNegateTest, NoHelloIntervalResetsOnlyTheHelloInterval)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1 hello-interval 11 dead-interval 44");

    ACCEPTS("no area 1 virtual-link 1.1.1.1 hello-interval");

    ASSERT_NE(link(), nullptr);
    EXPECT_FALSE(hasHello());
    EXPECT_EQ(dead(), 44u);
}

TEST_F(Internal_CliNegateTest, NoDeadIntervalResetsOnlyTheDeadInterval)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1 hello-interval 11 dead-interval 44");

    ACCEPTS("no area 1 virtual-link 1.1.1.1 dead-interval");

    ASSERT_NE(link(), nullptr);
    EXPECT_EQ(hello(), 11u);
    EXPECT_FALSE(hasDead());
}

TEST_F(Internal_CliNegateTest, NoAreaOptionKeepsTheArea)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 default-cost 5");
    ACCEPTS("area 1 virtual-link 1.1.1.1");

    ACCEPTS("no area 1 default-cost");

    ASSERT_NE(area(1), nullptr);
    EXPECT_FALSE(area(1)->get<&config::OspfAreaRegistry::DEFAULT_COST>().hasValue());
    EXPECT_NE(link(), nullptr);
}

TEST_F(Internal_CliNegateTest, NoAreaStubKeepsTheAreaAndItsLink)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 virtual-link 1.1.1.1");

    ACCEPTS("no area 1 stub");

    EXPECT_NE(link(), nullptr);
}

TEST_F(Internal_CliNegateTest, NoAreaAloneRemovesTheArea)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 default-cost 5");

    ACCEPTS("no area 1");

    EXPECT_EQ(area(1), nullptr);
}

TEST_F(Internal_CliNegateTest, NoOnAnOptionOfAMissingAreaCreatesNothing)
{
    ACCEPTS("router ospf 1");

    run("no area 9 virtual-link 1.1.1.1");

    EXPECT_EQ(area(9), nullptr);
}

// RESETS ELSEWHERE

TEST_F(Internal_CliNegateTest, NoInterfaceHelloIntervalResetsIt)
{
    ACCEPTS("interface GigabitEthernet 1");
    ACCEPTS("ip ospf hello-interval 11");
    ACCEPTS("ip ospf dead-interval 44");

    ACCEPTS("no ip ospf hello-interval");

    ASSERT_NE(gigabit(), nullptr);
    auto& timers = gigabit()->get<&config::InterfaceRegistry::IP_OSPF>().get()
        .get<&config::OspfGlobalInterfaceRegistry::GLOBAL_BASE>().get();
    EXPECT_FALSE(timers.get<&config::OspfGlobalInterfaceBaseRegistry::HELLO_INTERVAL>().hasValue());
    EXPECT_EQ(valueOf(timers.get<&config::OspfGlobalInterfaceBaseRegistry::DEAD_INTERVAL>()), 44u);
}

TEST_F(Internal_CliNegateTest, NoInterfaceMtuRestoresTheDefault)
{
    ACCEPTS("interface GigabitEthernet 1");
    ASSERT_NE(gigabit(), nullptr);
    const auto before = gigabit()->get<&config::InterfaceRegistry::MTU>().load();
    ACCEPTS("mtu 4000");

    ACCEPTS("no mtu");

    EXPECT_EQ(gigabit()->get<&config::InterfaceRegistry::MTU>().load(), before);
}

// ATTRIBUTES OUTSIDE THE KEY

// The interface is not part of the neighbor's key, so naming it clears it and leaves the neighbor.
TEST_F(Internal_CliNegateTest, NoEigrpNeighborInterfaceKeepsTheNeighbor)
{
    ACCEPTS("router eigrp 1");
    ACCEPTS("address-family ipv4");
    ACCEPTS("neighbor 10.0.10.2 GigabitEthernet 1");

    types::IPAddress address;
    ASSERT_TRUE(cli::utils::extractIPAddress("10.0.10.2", address));
    auto routers = global->getConfigs().get<&config::GlobalRegistry::ROUTER_EIGRP>();
    auto router = routers.find(1);
    ASSERT_NE(router, routers.end());
    auto instances = router->second->get<&config::EigrpNamedRegistry::V4_INSTANCES>();
    auto instance = instances.find(DEFAULT_VRF);
    ASSERT_NE(instance, instances.end());
    auto neighbors = instance->second->get<&config::EigrpRegistry::NEIGHBOR>();
    auto neighbor = neighbors.find(address);
    ASSERT_NE(neighbor, neighbors.end());
    ASSERT_TRUE(neighbor->second->get<&config::EigrpNeighborRegistry::INTERFACE>().hasValue());

    ACCEPTS("no neighbor 10.0.10.2 GigabitEthernet 1");

    neighbor = neighbors.find(address);
    ASSERT_NE(neighbor, neighbors.end());
    EXPECT_FALSE(neighbor->second->get<&config::EigrpNeighborRegistry::INTERFACE>().hasValue());
}

TEST_F(Internal_CliNegateTest, NoRouterOspfStillRemovesTheProcess)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("area 1 default-cost 5");
    ACCEPTS("exit");

    ACCEPTS("no router ospf 1");

    EXPECT_EQ(ospf(), nullptr);
}

// THE OTHER FIXES

TEST_F(Internal_CliNegateTest, Ospfv3AreaIsSavedInBothForms)
{
    ACCEPTS("interface GigabitEthernet 1");
    ACCEPTS("ospfv3 1 ipv4 area 0.0.0.7");
    ACCEPTS("ospfv3 1 ipv6 area 9");

    ASSERT_NE(gigabit(), nullptr);
    auto processes = gigabit()->get<&config::InterfaceRegistry::OSPFV3>();
    auto process = processes.find(1);
    ASSERT_NE(process, processes.end());

    auto& v4 = process->second->get<&config::OspfInterfaceAfRegistry::IPV4>().get();
    auto& v6 = process->second->get<&config::OspfInterfaceAfRegistry::IPV6>().get();
    EXPECT_EQ(valueOf(v4.get<&config::OspfGlobalInterfaceRegistry::AREA_ID>()), 7u);
    EXPECT_EQ(valueOf(v6.get<&config::OspfGlobalInterfaceRegistry::AREA_ID>()), 9u);
}

TEST_F(Internal_CliNegateTest, MaxMetricStartupTimeHoldsItsWholeRange)
{
    ACCEPTS("router ospf 1");
    ACCEPTS("max-metric router-lsa on-startup 86400");

    ASSERT_NE(ospf(), nullptr);
    EXPECT_EQ(valueOf(ospf()->get<&config::OspfRegistry::MAX_METRIC_ON_STARTUP_TIME>()), 86400u);

    ACCEPTS("no max-metric router-lsa on-startup");

    EXPECT_FALSE(ospf()->get<&config::OspfRegistry::MAX_METRIC_ON_STARTUP_TIME>().hasValue());
}
