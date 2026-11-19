// CliShowTest.cpp

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

#include <Global.h>
#include <RCU.hpp>
#include <VirtualRouter.h>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <command/Manager.h>
#include <http/rest/RestConsole.hpp>
#include <registry/show/ShowJson.h>

#include "mocks/MockFileSystem.hpp"
#include "routing/bgp/BgpProcess.h"
#include "routing/eigrp/core/Eigrp.h"
#include "routing/ospf/OspfProcess.h"
#include "registry/show/global/BgpShow.h"
#include "registry/show/global/EigrpShow.h"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/policy/PrefixListRegistry.h"
#include "registry/show/global/OspfShow.h"
#include "registry/show/global/SystemShow.h"
#include "services/dhcp/dhcpv4/DhcpServer.h"
#include "services/dhcp/dhcpv4/IPv4LeaseManager.h"
#include "services/dhcp/dhcpv4/IPv4Pool.h"

// Drives the real grammar, formats and renderer through a CliSession, the way a person at the prompt does.
class Internal_CliShowTest : public ::testing::Test
{
protected:
    static testing::NiceMock<cli::MockFileSystem>* fs;
    static std::string bin;

    // Each test gets its own command tree and Global: a Global patches its tree's bounded string space, and a process
    // that was removed and configured again is not something these tests are about.
    command::Manager* commands = nullptr;
    core::Global* global = nullptr;
    rest::RestConsole console;
    cli::CliSession* session = nullptr;

    static void SetUpTestSuite()
    {
        utils::RCU::registerThread();
        fs = new testing::NiceMock<cli::MockFileSystem>();
        bin = (std::filesystem::temp_directory_path() / ("cli-show-test-" + std::to_string(::getpid()) + ".bin")).string();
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
    }

    void TearDown() override
    {
        global->engine->destroySession(session);
        delete global;
        delete commands;
    }

    // Runs one line and returns what it printed; the line's acceptance is returned through @p accepted when asked for.
    std::string run(const std::string& line, bool* accepted = nullptr)
    {
        const bool ok = session->run(line);
        if (accepted) *accepted = ok;
        return console.take();
    }

    // Runs one line with a JSON document attached, as the REST API does, and returns the document.
    std::string runJson(const std::string& line)
    {
        show::JsonBuilder document;
        session->showJson = &document;
        session->run(line);
        session->showJson = nullptr;
        console.take();
        return document.str(false);
    }

    static bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
};

testing::NiceMock<cli::MockFileSystem>* Internal_CliShowTest::fs = nullptr;
std::string Internal_CliShowTest::bin;

// Runs each line as typed and fails the test on the first one the CLI refuses.
#define CONFIGURE(...) \
    for (const char* line : {__VA_ARGS__}) { bool ok = false; run(line, &ok); ASSERT_TRUE(ok) << "refused: " << line; }

TEST_F(Internal_CliShowTest, ShowVersionPrintsThePackage)
{
    const std::string out = run("show version");
    EXPECT_TRUE(contains(out, "Package:")) << out;
    EXPECT_TRUE(contains(out, "VirtualRouter")) << out;
    EXPECT_TRUE(contains(out, "Status:")) << out;
    EXPECT_TRUE(contains(out, "Combined")) << out;
}

TEST_F(Internal_CliShowTest, ShowArpSaysSoWhenTheTableIsEmpty)
{
    const std::string out = run("show arp");
    EXPECT_TRUE(contains(out, "ARP table is empty") || contains(out, "Hardware Addr")) << out;
    EXPECT_FALSE(contains(out, "Invalid input")) << out;
    EXPECT_FALSE(contains(out, "Incomplete Command")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpArpIsTheSameShowAsShowArp)
{
    EXPECT_EQ(run("show ip arp"), run("show arp"));
}

TEST_F(Internal_CliShowTest, IncludeKeepsOnlyTheMatchingLines)
{
    const std::string out = run("show version | include Package");
    EXPECT_TRUE(contains(out, "Package:")) << out;
    EXPECT_FALSE(contains(out, "Status:")) << out;
    EXPECT_FALSE(contains(out, "Combined")) << out;
}

TEST_F(Internal_CliShowTest, ExcludeDropsTheMatchingLines)
{
    const std::string out = run("show version | exclude Package");
    EXPECT_FALSE(contains(out, "Package:")) << out;
    EXPECT_TRUE(contains(out, "Status:")) << out;
}

TEST_F(Internal_CliShowTest, BeginStartsAtTheFirstMatchingLine)
{
    const std::string out = run("show version | begin Status");
    EXPECT_FALSE(contains(out, "Package:")) << out;
    EXPECT_TRUE(contains(out, "Status:")) << out;
    EXPECT_TRUE(contains(out, "Role:")) << out;
}

TEST_F(Internal_CliShowTest, AFilterTakesARegexAndAppliesToRunningConfig)
{
    CONFIGURE("configure terminal", "hostname lab1", "end");
    const std::string out = run("show running-config | include host.*lab");
    EXPECT_TRUE(contains(out, "hostname lab1")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, AFilterEndsWithTheLineItWasTypedOn)
{
    run("show version | include Package");
    // The next line carries no filter of its own, so it prints in full.
    EXPECT_TRUE(contains(run("show version"), "Status:"));
}

TEST_F(Internal_CliShowTest, APipeInFreeTextIsNotAnOutputFilter)
{
    CONFIGURE("configure terminal", "interface gigabitethernet 1", "description uplink | include bundle", "end");

    const std::string out = run("show running-config interface gigabitethernet 1");
    EXPECT_TRUE(contains(out, "description uplink | include bundle")) << out;
}

TEST_F(Internal_CliShowTest, AChainedFilterIsRefusedRatherThanMatchingTheWrongLines)
{
    bool accepted = true;
    const std::string out = run("show version | include Package | exclude Combined", &accepted);
    EXPECT_FALSE(accepted) << out;
    EXPECT_TRUE(contains(out, "Invalid input")) << out;
}

TEST_F(Internal_CliShowTest, ABeginFilterThatNeverMatchesPrintsNoOutputLines)
{
    const std::string out = run("show version | begin NoSuchLineAnywhere");
    EXPECT_FALSE(contains(out, "Package:")) << out;
    EXPECT_FALSE(contains(out, "Status:")) << out;
}

TEST_F(Internal_CliShowTest, ADoShowKeepsItsOutputFilter)
{
    CONFIGURE("configure terminal");

    const std::string out = run("do show version | include Package");
    EXPECT_TRUE(contains(out, "Package:")) << out;
    EXPECT_FALSE(contains(out, "Status:")) << out;
}

// Installs a route the way a protocol would and waits for the RIB to take it.
static void installRoute(core::Global& global, uint32_t prefix, uint8_t length, core::RouteSource source, uint8_t distance,
                         uint64_t metric, std::vector<std::pair<std::optional<uint32_t>, float>> hops)
{
    auto* entry = new core::RibEntry<uint32_t>();
    entry->prefix = prefix;
    entry->length = length;
    entry->source = source;
    entry->adminDistance = distance;
    entry->metric = metric;
    for (const auto& [gateway, port] : hops)
    {
        const interface::InterfaceKey key(interface::InterfaceType::GIGABIT_ETHERNET, port);
        if (gateway) entry->addNextHop(*gateway, key);
        else entry->addNextHopInterface(key.getId());
    }
    core::VirtualRouter* vrf = global.getRoutingInstance();
    vrf->getRib().addRoute(entry);
    vrf->getRib().wait<uint32_t>();
}

TEST_F(Internal_CliShowTest, ShowIpRouteGroupsRoutesByNetworkAndNamesTheGateway)
{
    installRoute(*global, 0x0A000000, 24, core::RouteSource::CONNECTED, 0, 0, {{std::nullopt, 1}});
    installRoute(*global, 0x0A010000, 16, core::RouteSource::OSPF_INTRA, 110, 20, {{0x0A000002u, 1}});
    installRoute(*global, 0xAC100000, 12, core::RouteSource::STATIC, 1, 0, {{0x0A000002u, 1}, {0x0A000003u, 2}});
    installRoute(*global, 0, 0, core::RouteSource::STATIC, 1, 0, {{0x0A000002u, 1}});

    const std::string out = run("show ip route");
    EXPECT_TRUE(contains(out, "Gateway of last resort is 10.0.0.2 to network 0.0.0.0")) << out;
    // 10.0.0.0/24 and 10.1.0.0/16 share the classful network 10.0.0.0/8 but not a mask.
    EXPECT_TRUE(contains(out, "10.0.0.0/8 is variably subnetted, 2 subnets, 2 masks")) << out;
    EXPECT_TRUE(contains(out, "C")) << out;
    EXPECT_TRUE(contains(out, "10.0.0.0/24")) << out;
    EXPECT_TRUE(contains(out, "is directly connected")) << out;
    EXPECT_TRUE(contains(out, "10.1.0.0/16")) << out;
    EXPECT_TRUE(contains(out, "[110/20]")) << out;
    EXPECT_TRUE(contains(out, "via 10.0.0.2")) << out;
    EXPECT_TRUE(contains(out, "172.16.0.0/12")) << out;
    EXPECT_TRUE(contains(out, "[1/0]")) << out;
    // The second equal-cost next hop is listed under its route.
    EXPECT_TRUE(contains(out, "via 10.0.0.3")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpRouteNamesAProtocolToKeepOnlyItsRoutes)
{
    installRoute(*global, 0x0A000000, 24, core::RouteSource::CONNECTED, 0, 0, {{std::nullopt, 1}});
    installRoute(*global, 0x0A010000, 16, core::RouteSource::OSPF_INTRA, 110, 20, {{0x0A000002u, 1}});

    const std::string ospf = run("show ip route ospf");
    EXPECT_TRUE(contains(ospf, "10.1.0.0/16")) << ospf;
    EXPECT_FALSE(contains(ospf, "10.0.0.0/24")) << ospf;

    const std::string connected = run("show ip route connected");
    EXPECT_TRUE(contains(connected, "10.0.0.0/24")) << connected;
    EXPECT_FALSE(contains(connected, "10.1.0.0/16")) << connected;
}

TEST_F(Internal_CliShowTest, ShowIpRouteNamingAnAddressShowsTheRouteItWouldTake)
{
    installRoute(*global, 0x0A000000, 8, core::RouteSource::STATIC, 1, 0, {{0x0A000002u, 1}});
    installRoute(*global, 0x0A010000, 16, core::RouteSource::OSPF_INTRA, 110, 20, {{0x0A000003u, 2}});

    const std::string out = run("show ip route 10.1.2.3");
    EXPECT_TRUE(contains(out, "10.1.0.0/16")) << out;   // The longest prefix holding the address.
    EXPECT_FALSE(contains(out, "10.0.0.0/8")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, ShowClockPrintsTheDate)
{
    const std::string out = run("show clock");
    EXPECT_TRUE(contains(out, "UTC")) << out;
    EXPECT_TRUE(contains(out, "202")) << out; // The year.
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, ShowVrfListsTheDefaultVrf)
{
    const std::string out = run("show vrf");
    EXPECT_TRUE(contains(out, "Name")) << out;
    EXPECT_TRUE(contains(out, "default")) << out;
    EXPECT_TRUE(contains(out, "ipv4")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpv6InterfaceBriefAcceptsTheCommand)
{
    const std::string out = run("show ipv6 interface brief");
    EXPECT_FALSE(contains(out, "Invalid")) << out;
    EXPECT_FALSE(contains(out, "Incomplete")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpRouteSummaryCountsRoutesBySource)
{
    installRoute(*global, 0x0A000000, 24, core::RouteSource::CONNECTED, 0, 0, {{std::nullopt, 1}});
    installRoute(*global, 0x0A010000, 16, core::RouteSource::OSPF_INTRA, 110, 20, {{0x0A000002u, 1}});
    installRoute(*global, 0x0B010000, 16, core::RouteSource::OSPF_INTRA, 110, 30, {{0x0A000002u, 1}});

    const std::string out = run("show ip route summary");
    EXPECT_TRUE(contains(out, "IP routing table name is")) << out;
    EXPECT_TRUE(contains(out, "default (0x0)")) << out;
    EXPECT_TRUE(contains(out, "Route Source")) << out;
    EXPECT_TRUE(contains(out, "connected")) << out;
    EXPECT_TRUE(contains(out, "ospf")) << out;
    EXPECT_TRUE(contains(out, "Total")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpv6RouteListsTheV6Table)
{
    auto* entry = new core::RibEntry<__uint128_t>();
    entry->prefix = (static_cast<__uint128_t>(0x20010db800000000ULL) << 64);
    entry->length = 64;
    entry->source = core::RouteSource::STATIC;
    entry->adminDistance = 1;
    entry->metric = 0;
    entry->addNextHopInterface(interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1).getId());
    global->getRoutingInstance()->getRib().addRoute(entry);
    global->getRoutingInstance()->getRib().wait<__uint128_t>();

    const std::string out = run("show ipv6 route");
    EXPECT_TRUE(contains(out, "2001:db8::/64")) << out;
    EXPECT_TRUE(contains(out, "[1/0]")) << out;
    EXPECT_TRUE(contains(out, "directly connected")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpv6RouteSaysSoWhenThereAreNone)
{
    EXPECT_TRUE(contains(run("show ipv6 route"), "No IPv6 routes"));
}

TEST_F(Internal_CliShowTest, AQualifierTheRouterDoesNotServeIsRefusedNotIgnored)
{
    // Each of these sits under a show that has an answer; printing that answer would pass off a different question's.
    for (const char* line : {"show ip route profile", "show ip route repair-paths", "show ip route loops"})
    {
        const std::string out = run(line);
        EXPECT_TRUE(contains(out, "is not supported by this router")) << line << ":\n" << out;
        EXPECT_FALSE(contains(out, "Codes:")) << line << ":\n" << out;
        EXPECT_FALSE(contains(out, "MTU")) << line << ":\n" << out;
    }
}

TEST_F(Internal_CliShowTest, RunningConfigNamesAnInterfaceToShowOnlyItsBlock)
{
    CONFIGURE("configure terminal", "hostname lab1", "interface gigabitethernet 1", "description uplink", "exit",
              "interface gigabitethernet 2", "description other", "end");
    const std::string one = run("show running-config interface gigabitethernet 1");
    EXPECT_TRUE(contains(one, "interface GigabitEthernet 1")) << one;
    EXPECT_TRUE(contains(one, "description uplink")) << one;
    EXPECT_FALSE(contains(one, "description other")) << one;
    EXPECT_FALSE(contains(one, "hostname lab1")) << one;

    // `brief` and `full` are the same text here.
    EXPECT_TRUE(contains(run("show running-config brief"), "hostname lab1"));
}

TEST_F(Internal_CliShowTest, TheQualifiersOfOtherShowsAreRefusedToo)
{
    for (const char* line : {"show clock detail", "show ipv6 route multicast", "show running-config all"})
    {
        const std::string out = run(line);
        // `all` is valid grammar; the others carry a qualifier these shows do not serve.
        if (std::string(line).find("all") == std::string::npos)
            EXPECT_TRUE(contains(out, "is not supported by this router")) << line << ":\n" << out;
    }
    EXPECT_TRUE(contains(run("show running-config all"), "is not supported by this router"));
}

TEST_F(Internal_CliShowTest, ShowIpDhcpBindingSaysSoWhenThereIsNoServer)
{
    const std::string out = run("show ip dhcp binding");
    EXPECT_TRUE(contains(out, "No DHCP bindings")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
    EXPECT_TRUE(contains(run("show ip dhcp binding assigned"), "is not supported by this router"));
}

TEST_F(Internal_CliShowTest, ShowStartupConfigReadsTheSavedFile)
{
    EXPECT_TRUE(contains(run("show startup-config"), "startup-config is not present"));

    fs->setupMockFile("./dir/configs.json", "hostname saved\ninterface GigabitEthernet 1\n description kept\n");
    const std::string out = run("show startup-config");
    EXPECT_TRUE(contains(out, "hostname saved")) << out;
    EXPECT_TRUE(contains(out, "description kept")) << out;
    EXPECT_TRUE(contains(run("show startup-config | include hostname"), "hostname saved"));
    EXPECT_FALSE(contains(run("show startup-config | include hostname"), "description kept"));
    EXPECT_TRUE(contains(run("show startup-config linenum"), "is not supported by this router"));
    fs->setupMockFile("./dir/configs.json", "{}");
}

TEST_F(Internal_CliShowTest, TheDhcpBindingStatListsEachLeaseOfEachScope)
{
    // No DhcpServer can be built (its constructor has no definition), so the stat is given the lease stores directly.
    services::dhcp::Configs configs;
    services::dhcp::IPv4Pool pool(global->timeManager);
    services::dhcp::IPv4LeaseManager leases(pool, configs);
    pool.setLeaseManager(&leases);

    uint32_t network = 0xC0A80100, gateway = 0xC0A80101;
    uint8_t prefix = 24;
    ASSERT_TRUE(pool.adjustPool(&network, &prefix, &gateway));

    const uint8_t mac[6] = {0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0x01};
    services::dhcp::ClientID client(mac, sizeof(mac));
    const uint32_t ip = leases.createLease(client, 3600, 1800, 3150);
    ASSERT_NE(ip, 0u);

    const auto snapshot = leases.snapshot();
    ASSERT_EQ(snapshot.size(), 1u);
    EXPECT_EQ(snapshot[0].ip, ip);
    EXPECT_EQ(snapshot[0].clientId, "02aabbccdd01");
    EXPECT_GT(snapshot[0].secondsLeft, 3500);
    EXPECT_LE(snapshot[0].secondsLeft, 3600);

    show::dhcp::Stat stat(*global, std::vector<const services::dhcp::IPv4LeaseManager*>{&leases});
    const auto rows = stat.bindings();
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].address, types::IPv4Address(ip).toString());
    EXPECT_EQ(rows[0].client_id, "02aabbccdd01");
    EXPECT_FALSE(rows[0].lease_expiration.empty());
    EXPECT_EQ(rows[0].state, "Active");
    EXPECT_TRUE(show::dhcp::Stat::serves(::utils::tokenHash("ip-dhcp-binding")));
}

TEST_F(Internal_CliShowTest, ShowIpPrefixListListsEachListWithItsEntriesInOrder)
{
    EXPECT_TRUE(contains(run("show ip prefix-list"), "No prefix lists configured"));

    // The config grammar has no bindings for `ip prefix-list` yet, so the registry is filled directly.
    using List = config::PrefixListRegistry<types::IPv4Prefix>;
    using Entry = std::tuple<uint32_t, config::IgnoreCompare<types::IPv4Prefix>, config::IgnoreCompare<uint8_t>, config::IgnoreCompare<uint8_t>>;
    auto lists = global->getConfigs().get<&config::GlobalRegistry::IP_PREFIX_LIST>();
    List* lab = lists.emplaceBack("LAB");
    List* other = lists.emplaceBack("OTHER");
    ASSERT_NE(lab, nullptr);
    ASSERT_NE(other, nullptr);
    lab->get<&List::DENY>().add(Entry{20, types::IPv4Prefix(0x0A090000, 16), 0, 0});
    lab->get<&List::PERMIT>().add(Entry{10, types::IPv4Prefix(0x0A000000, 8), 16, 24});
    other->get<&List::PERMIT>().add(Entry{5, types::IPv4Prefix(0xAC100000, 12), 0, 0});

    const std::string out = run("show ip prefix-list");
    EXPECT_TRUE(contains(out, "ip prefix-list LAB: 2 entries")) << out;
    EXPECT_TRUE(contains(out, "seq 10")) << out;
    EXPECT_TRUE(contains(out, "10.0.0.0/8")) << out;
    EXPECT_TRUE(contains(out, "ge 16")) << out;
    EXPECT_TRUE(contains(out, "le 24")) << out;
    EXPECT_TRUE(contains(out, "deny")) << out;
    EXPECT_LT(out.find("seq 10"), out.find("seq 20")) << out; // Sequence order, not permit-then-deny.
    EXPECT_TRUE(contains(out, "ip prefix-list OTHER: 1 entries")) << out;

    const std::string one = run("show ip prefix-list OTHER");
    EXPECT_TRUE(contains(one, "OTHER")) << one;
    EXPECT_FALSE(contains(one, "LAB")) << one;
    EXPECT_TRUE(contains(run("show ip prefix-list detail"), "is not supported by this router"));
}

TEST_F(Internal_CliShowTest, TheHistoryStatListsTheCommandsOneToALine)
{
    show::history::Stat stat(*global, std::vector<std::string>{"enable", "show clock", "show history"});
    const auto rows = stat.history();
    ASSERT_EQ(rows.size(), 3u);
    EXPECT_EQ(rows[0].command, "enable");
    EXPECT_EQ(rows[2].command, "show history");
    EXPECT_TRUE(show::history::Stat(*global, {}).history().empty());

    // A headless session records nothing typed at a terminal, so its history is empty rather than absent.
    EXPECT_FALSE(contains(run("show history"), "Invalid"));
    EXPECT_FALSE(contains(run("show history"), "${"));
    EXPECT_TRUE(contains(run("show history all"), "is not supported by this router"));
}

TEST_F(Internal_CliShowTest, AShowForAFeatureTheRouterLacksPrintsItsEmptyStateOrSaysSo)
{
    // These formats define an empty state, which is what an absent feature has to show.
    EXPECT_TRUE(contains(run("show vlans"), "No VLANs configured")) << run("show vlans");
    EXPECT_TRUE(contains(run("show spanning-tree"), "No spanning tree instances exist"));
    // This one is only labels, so printing it would be a column of blanks.
    const std::string snmp = run("show snmp");
    EXPECT_TRUE(contains(snmp, "not available on this router")) << snmp;
    EXPECT_FALSE(contains(snmp, "Chassis:")) << snmp;
    EXPECT_FALSE(contains(run("show vlans"), "Invalid")) ;
}

TEST_F(Internal_CliShowTest, ShowIpProtocolsWithNoProtocolConfiguredPrintsOnlyTheHeader)
{
    bool ok = false;
    const std::string out = run("show ip protocols", &ok);
    EXPECT_TRUE(ok) << out;
    EXPECT_TRUE(contains(out, "IP Routing is NSF aware")) << out;
    EXPECT_FALSE(contains(out, "Routing Protocol is")) << out;

    CONFIGURE("configure terminal", "router ospf 1", "end");
    const std::string withOspf = run("show ip protocols");
    EXPECT_TRUE(contains(withOspf, "Routing Protocol is \"ospf 1\"")) << withOspf;
}

TEST_F(Internal_CliShowTest, AnOspfShowWithNoProcessSaysNothingIsConfigured)
{
    bool ok = false;
    const std::string none = run("show ip ospf neighbor", &ok);
    EXPECT_TRUE(ok) << none;
    EXPECT_TRUE(contains(none, "Nothing is configured to show")) << none;
    EXPECT_FALSE(contains(none, "Invalid")) << none;
    EXPECT_TRUE(contains(run("show ip ospf database router"), "Nothing is configured to show"));

    // A process that is asked for by number and is not there stays refused.
    CONFIGURE("configure terminal", "router ospf 1", "end");
    run("show ip ospf 9 neighbor", &ok);
    EXPECT_FALSE(ok);
}

TEST_F(Internal_CliShowTest, AnOspfViewTheProtocolDoesNotKeepSaysSoRatherThanNoProcesses)
{
    CONFIGURE("configure terminal", "router ospf 1", "end");
    const std::string out = run("show ip ospf border-routers");
    EXPECT_TRUE(contains(out, "not available on this router")) << out;
    EXPECT_FALSE(contains(out, "No OSPF processes")) << out;
}

TEST_F(Internal_CliShowTest, ShowIpRouteWithNoRoutesStillPrintsTheHeader)
{
    const std::string out = run("show ip route");
    EXPECT_TRUE(contains(out, "Gateway of last resort is not set")) << out;
    EXPECT_FALSE(contains(out, "Invalid")) << out;
}

TEST_F(Internal_CliShowTest, ShowRunningConfigPrintsTheConfiguration)
{
    CONFIGURE("configure terminal", "hostname lab1", "end");
    EXPECT_TRUE(contains(run("show running-config"), "hostname lab1"));
}

TEST_F(Internal_CliShowTest, EigrpNeighborsPrintsEachAdjacency)
{
    CONFIGURE("configure terminal", "router eigrp 1", "address-family ipv4", "exit-address-family", "end");
    auto* eigrp = global->getRoutingInstance(DEFAULT_VRF)->getEigrpAutonomousSystem(1, types::AddressFamily::IPv4);
    ASSERT_NE(eigrp, nullptr);

    auto row = std::make_shared<show::eigrp::Neighbor>(types::IPAddress{uint32_t{0xC0A80102}}, interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1));
    row->neighbor_hold.store(13);
    row->neighbor_srtt.store(4);
    row->neighbor_rto.store(200);
    row->neighbor_sequence.store(7);
    row->came_up(std::chrono::steady_clock::now().time_since_epoch().count());
    row->neighbor_handle.store(eigrp->stat.neighbors.push_front(row));

    const std::string out = run("show eigrp ipv4 1 neighbors");
    EXPECT_TRUE(contains(out, "EIGRP-IPv4 VR(default) Address-Family Neighbors for AS(1)")) << out;
    EXPECT_TRUE(contains(out, "192.168.1.2")) << out;
    EXPECT_TRUE(contains(out, "GigabitEthernet 1")) << out;
    EXPECT_FALSE(contains(out, "No EIGRP neighbors")) << out;
}

TEST_F(Internal_CliShowTest, EigrpNeighborsSaysSoWhenThereAreNone)
{
    CONFIGURE("configure terminal", "router eigrp 1", "address-family ipv4", "exit-address-family", "end");
    const std::string out = run("show eigrp ipv4 1 neighbors");
    EXPECT_TRUE(contains(out, "No EIGRP neighbors")) << out;
}

// Interface rows are read through the process registry's af-interface list, so only a real EigrpInterface supplies one (CliLiveShowTest covers a populated list).
TEST_F(Internal_CliShowTest, EigrpInterfacesSaysSoWhenNoInterfaceRunsIt)
{
    CONFIGURE("configure terminal", "router eigrp 1", "address-family ipv4", "exit-address-family", "end");

    const std::string out = run("show eigrp ipv4 1 interfaces");
    EXPECT_TRUE(contains(out, "Address-Family Interfaces for AS(1)")) << out;
    EXPECT_TRUE(contains(out, "No EIGRP interfaces")) << out;
}

TEST_F(Internal_CliShowTest, OspfNeighborsPrintsEachNeighbor)
{
    CONFIGURE("configure terminal", "router ospf 1", "end");
    auto* ospf = global->getRoutingInstance(DEFAULT_VRF)->getOspf(1);
    ASSERT_NE(ospf, nullptr);

    auto row = std::make_shared<show::ospf::Neighbor>("192.168.1.2", 0xC0A80102, 0, "GigabitEthernet 1", 1500);
    row->publish(7, 0, 1, 0xC0A80102, 0xC0A80101);
    ospf->stat.neighbors.push_front(row);

    const std::string out = run("show ip ospf 1 neighbors");
    EXPECT_TRUE(contains(out, "OSPF-IPv4 VR(default) Neighbors for Process 1")) << out;
    EXPECT_TRUE(contains(out, "Router is internal")) << out;
    EXPECT_TRUE(contains(out, "192.168.1.2")) << out;
    EXPECT_TRUE(contains(out, "FULL")) << out;
    EXPECT_TRUE(contains(out, "SLAVE")) << out;
    EXPECT_TRUE(contains(out, "1500")) << out;
    EXPECT_FALSE(contains(out, "No OSPF neighbors")) << out;
}

TEST_F(Internal_CliShowTest, OspfInterfacesPrintsEachInterface)
{
    CONFIGURE("configure terminal", "router ospf 1", "end");
    auto* ospf = global->getRoutingInstance(DEFAULT_VRF)->getOspf(1);
    ASSERT_NE(ospf, nullptr);

    auto row = std::make_shared<show::ospf::Interface>("GigabitEthernet 1", "192.168.1.1/24", 0);
    row->publish(0, show::ospf::names::IF_DR, 10, 1, 2);
    ospf->stat.interfaces.push_front(row);

    const std::string out = run("show ip ospf 1 interfaces");
    EXPECT_TRUE(contains(out, "OSPF-IPv4 VR(default) Interfaces for Process 1")) << out;
    EXPECT_TRUE(contains(out, "GigabitEthernet 1")) << out;
    EXPECT_TRUE(contains(out, "192.168.1.1/24")) << out;
    EXPECT_TRUE(contains(out, "BROADCAST")) << out;
    EXPECT_TRUE(contains(out, "DR")) << out;
    EXPECT_FALSE(contains(out, "No OSPF interfaces")) << out;
}

TEST_F(Internal_CliShowTest, BgpSummaryPrintsTheProcessAndItsPeers)
{
    CONFIGURE("configure terminal", "router bgp 65001", "end");
    auto* bgp = global->getBgp();
    ASSERT_NE(bgp, nullptr);

    auto row = std::make_shared<show::bgp::Neighbor>("10.0.0.2", "default");
    row->set_remote_as(65002);
    row->set_state(show::bgp::ESTABLISHED);
    bgp->stat.neighbors.push_front(row);

    const std::string out = run("show bgp 65001 summary");
    EXPECT_TRUE(contains(out, "local AS number 65001")) << out;
    EXPECT_TRUE(contains(out, "10.0.0.2")) << out;
    EXPECT_TRUE(contains(out, "65002")) << out;
    EXPECT_TRUE(contains(out, "Established")) << out;
    EXPECT_FALSE(contains(out, "No BGP neighbors")) << out;
}

TEST_F(Internal_CliShowTest, BgpNeighborsPrintsLinkTypeAndRouterId)
{
    CONFIGURE("configure terminal", "router bgp 65001", "end");
    auto* bgp = global->getBgp();
    ASSERT_NE(bgp, nullptr);

    auto row = std::make_shared<show::bgp::Neighbor>("10.0.0.2", "default");
    row->set_remote_as(65002);
    row->set_router_id(0x0A000009);
    row->set_ebgp(true);
    row->set_state(1);
    bgp->stat.neighbors.push_front(row);

    const std::string out = run("show bgp 65001 neighbors");
    EXPECT_TRUE(contains(out, "10.0.0.2")) << out;
    EXPECT_TRUE(contains(out, "external")) << out;
    EXPECT_TRUE(contains(out, "10.0.0.9")) << out;
    EXPECT_TRUE(contains(out, "Connect")) << out;
}

TEST_F(Internal_CliShowTest, BgpSummaryWithNoPeersSaysSo)
{
    CONFIGURE("configure terminal", "router bgp 65001", "end");
    EXPECT_TRUE(contains(run("show bgp 65001 summary"), "No BGP neighbors"));
}

TEST_F(Internal_CliShowTest, AShowNeverCreatesTheProcessItNames)
{
    bool ok = true;
    run("show eigrp ipv4 99 neighbors", &ok);
    EXPECT_FALSE(ok);
    run("show ip ospf 7 neighbors", &ok);
    EXPECT_FALSE(ok);
    run("show bgp 123 summary", &ok);
    EXPECT_FALSE(ok);

    const std::string config = run("show running-config");
    EXPECT_FALSE(contains(config, "router eigrp")) << config;
    EXPECT_FALSE(contains(config, "router ospf")) << config;
    EXPECT_FALSE(contains(config, "router bgp")) << config;
}

TEST_F(Internal_CliShowTest, AnUnnumberedEigrpShowUsesTheOnlyProcess)
{
    CONFIGURE("configure terminal", "router eigrp 5", "address-family ipv4", "exit-address-family", "end");
    const std::string out = run("show eigrp ipv4 neighbors");
    EXPECT_TRUE(contains(out, "Address-Family Neighbors for AS(5)")) << out;
    EXPECT_TRUE(contains(out, "No EIGRP neighbors")) << out;
    EXPECT_TRUE(contains(run("show eigrp ipv4 interfaces"), "Address-Family Interfaces for AS(5)"));
}

TEST_F(Internal_CliShowTest, AnUnnumberedEigrpShowSaysSoWhenNothingIsConfigured)
{
    bool ok = false;
    const std::string out = run("show eigrp ipv4 neighbors", &ok);
    EXPECT_TRUE(ok);
    EXPECT_TRUE(contains(out, "Nothing is configured to show")) << out;
}

TEST_F(Internal_CliShowTest, AnUnnumberedEigrpShowCoversEveryProcess)
{
    CONFIGURE("configure terminal", "router eigrp 5", "address-family ipv4", "exit-address-family",
              "router eigrp 6", "address-family ipv4", "exit-address-family", "end");
    for (const char* line : {"show eigrp ipv4 neighbors", "show eigrp ipv4 interfaces"})
    {
        const std::string out = run(line);
        EXPECT_TRUE(contains(out, "for AS(5)")) << line << "\n" << out;
        EXPECT_TRUE(contains(out, "for AS(6)")) << line << "\n" << out;
    }
}

TEST_F(Internal_CliShowTest, AnUnnumberedOspfShowUsesTheProcessesOfTheVrf)
{
    CONFIGURE("configure terminal", "router ospf 1", "exit", "router ospf 2", "end");
    auto* vrf = global->getRoutingInstance(DEFAULT_VRF);
    for (uint16_t id : {1, 2})
    {
        auto* ospf = vrf->getOspf(id);
        ASSERT_NE(ospf, nullptr);
        ospf->stat.neighbors.push_front(std::make_shared<show::ospf::Neighbor>(
            "192.168." + std::to_string(id) + ".2", 0xC0A80002 + (id << 8), 0, "GigabitEthernet 1", 1500));
    }

    for (const char* line : {"show ip ospf neighbor", "show ip ospf interface"})
    {
        const std::string out = run(line);
        EXPECT_TRUE(contains(out, "for Process 1")) << line << "\n" << out;
        EXPECT_TRUE(contains(out, "for Process 2")) << line << "\n" << out;
    }
    EXPECT_TRUE(contains(run("show ip ospf neighbor"), "192.168.1.2"));
    EXPECT_TRUE(contains(run("show ip ospf neighbor"), "192.168.2.2"));
}

TEST_F(Internal_CliShowTest, AFormatIsOnlyRenderedAgainstAStatSpelledForIt)
{
    CONFIGURE("configure terminal", "router eigrp 5", "address-family ipv4", "exit-address-family", "router ospf 1", "end");
    const std::string eigrp = run("show eigrp ipv4 neighbors");
    EXPECT_FALSE(contains(eigrp, "OSPF")) << eigrp;
    const std::string ospf = run("show ip ospf neighbor");
    EXPECT_FALSE(contains(ospf, "EIGRP")) << ospf;
}

TEST_F(Internal_CliShowTest, RemovingAnEigrpProcessTearsItDownAndItCanBeConfiguredAgain)
{
    auto* vrf = global->getRoutingInstance(DEFAULT_VRF);
    CONFIGURE("configure terminal", "router eigrp 1", "address-family ipv4", "exit-address-family", "end");
    ASSERT_NE(vrf->getEigrpAutonomousSystem(1, types::AddressFamily::IPv4), nullptr);
    EXPECT_TRUE(contains(run("show eigrp ipv4 1 neighbors"), "AS(1)"));

    CONFIGURE("configure terminal", "no router eigrp 1", "end");
    EXPECT_EQ(vrf->getEigrpAutonomousSystem(1, types::AddressFamily::IPv4), nullptr);
    const std::string config = run("show running-config");
    EXPECT_FALSE(contains(config, "router eigrp")) << config;

    CONFIGURE("configure terminal", "router eigrp 1", "address-family ipv4", "exit-address-family", "end");
    ASSERT_NE(vrf->getEigrpAutonomousSystem(1, types::AddressFamily::IPv4), nullptr);
    const std::string again = run("show eigrp ipv4 1 neighbors");
    EXPECT_TRUE(contains(again, "Address-Family Neighbors for AS(1)")) << again;
    EXPECT_TRUE(contains(run("show running-config"), "router eigrp 1"));
}

TEST_F(Internal_CliShowTest, RemovingAnOspfOrBgpProcessAlsoLetsItBeConfiguredAgain)
{
    CONFIGURE("configure terminal", "router ospf 1", "exit", "router bgp 65001", "end");
    CONFIGURE("configure terminal", "no router bgp 65001", "no router ospf 1", "end");
    EXPECT_EQ(global->getRoutingInstance(DEFAULT_VRF)->getOspf(1), nullptr);
    EXPECT_EQ(global->getBgp(), nullptr);

    CONFIGURE("configure terminal", "router ospf 1", "exit", "router bgp 65001", "end");
    EXPECT_TRUE(contains(run("show ip ospf 1 neighbors"), "Neighbors for Process 1"));
    EXPECT_TRUE(contains(run("show bgp 65001 summary"), "local AS number 65001"));
}

TEST_F(Internal_CliShowTest, RemovingAnOspfProcessLeavesTheNextCommandAtTheSameScope)
{
    CONFIGURE("configure terminal", "router ospf 1", "exit", "router bgp 65001", "exit");
    CONFIGURE("no router ospf 1", "no router bgp 65001");
    CONFIGURE("router bgp 65001", "exit", "router ospf 2", "exit", "end");
    EXPECT_TRUE(contains(run("show ip ospf 2 neighbors"), "Neighbors for Process 2"));
    EXPECT_TRUE(contains(run("show bgp 65001 summary"), "local AS number 65001"));
}


// THE SAME POPULATED SHOWS, AS THE STRUCTURE THE REST API RETURNS

TEST_F(Internal_CliShowTest, JsonIpRouteListsEachRouteAsAnObject)
{
    installRoute(*global, 0x0A000000, 24, core::RouteSource::CONNECTED, 0, 0, {{std::nullopt, 1}});
    installRoute(*global, 0x0A010000, 16, core::RouteSource::OSPF_INTRA, 110, 20, {{0x0A000002u, 1}});

    const std::string json = runJson("show ip route");
    EXPECT_TRUE(contains(json, "\"network\":\"10.0.0.0/8\"")) << json;
    EXPECT_TRUE(contains(json, "\"subnets\":2")) << json;
    EXPECT_TRUE(contains(json, "\"code\":\"C\",\"prefix\":\"10.0.0.0/24\"")) << json;
    EXPECT_TRUE(contains(json, "\"code\":\"O\",\"prefix\":\"10.1.0.0/16\",\"distance-metric\":\"[110/20]\"")) << json;
    EXPECT_FALSE(contains(json, "\"lines\"")) << json;
}

TEST_F(Internal_CliShowTest, JsonEigrpNeighborsListsEachAdjacency)
{
    CONFIGURE("configure terminal", "router eigrp 1", "address-family ipv4", "exit-address-family", "end");
    auto* eigrp = global->getRoutingInstance(DEFAULT_VRF)->getEigrpAutonomousSystem(1, types::AddressFamily::IPv4);
    ASSERT_NE(eigrp, nullptr);

    auto row = std::make_shared<show::eigrp::Neighbor>(types::IPAddress{uint32_t{0xC0A80102}}, interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1));
    row->neighbor_hold.store(13);
    row->neighbor_srtt.store(4);
    row->neighbor_rto.store(200);
    row->neighbor_sequence.store(7);
    row->came_up(std::chrono::steady_clock::now().time_since_epoch().count());
    row->neighbor_handle.store(eigrp->stat.neighbors.push_front(row));

    const std::string json = runJson("show eigrp ipv4 1 neighbors");
    EXPECT_TRUE(contains(json, "\"as-number\":1")) << json;
    EXPECT_TRUE(contains(json, "\"address\":\"192.168.1.2\"")) << json;
    EXPECT_TRUE(contains(json, "\"hold\":13")) << json;
    EXPECT_TRUE(contains(json, "\"srtt\":4,\"rto\":200")) << json;
    EXPECT_FALSE(contains(json, "\"lines\"")) << json;
}

TEST_F(Internal_CliShowTest, JsonOspfNeighborsListsEachNeighbor)
{
    CONFIGURE("configure terminal", "router ospf 1", "end");
    auto* ospf = global->getRoutingInstance(DEFAULT_VRF)->getOspf(1);
    ASSERT_NE(ospf, nullptr);

    auto row = std::make_shared<show::ospf::Neighbor>("192.168.1.2", 0xC0A80102, 0, "GigabitEthernet 1", 1500);
    row->publish(7, 0, 1, 0xC0A80102, 0xC0A80101);
    ospf->stat.neighbors.push_front(row);

    const std::string json = runJson("show ip ospf 1 neighbors");
    EXPECT_TRUE(contains(json, "\"process-id\":1")) << json;
    EXPECT_TRUE(contains(json, "\"address\":\"192.168.1.2\"")) << json;
    EXPECT_TRUE(contains(json, "\"state\":\"FULL\"")) << json;
    EXPECT_TRUE(contains(json, "\"mtu\":1500")) << json;
    EXPECT_FALSE(contains(json, "\"lines\"")) << json;
}

TEST_F(Internal_CliShowTest, JsonBgpSummaryListsEachPeer)
{
    CONFIGURE("configure terminal", "router bgp 65001", "end");
    auto* bgp = global->getBgp();
    ASSERT_NE(bgp, nullptr);

    auto row = std::make_shared<show::bgp::Neighbor>("10.0.0.2", "default");
    row->set_remote_as(65002);
    row->set_state(show::bgp::ESTABLISHED);
    bgp->stat.neighbors.push_front(row);

    const std::string json = runJson("show bgp 65001 summary");
    EXPECT_TRUE(contains(json, "\"as-number\":65001")) << json;
    EXPECT_TRUE(contains(json, "\"neighbor\":\"10.0.0.2\"")) << json;
    EXPECT_TRUE(contains(json, "\"remote-as\":65002")) << json;
    EXPECT_TRUE(contains(json, "\"state\":\"Established\"")) << json;
    EXPECT_FALSE(contains(json, "\"lines\"")) << json;
}
