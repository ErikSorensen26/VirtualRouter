// CliLiveShowTest.cpp

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include <Global.h>
#include <RCU.hpp>
#include <VirtualRouter.h>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <command/Manager.h>
#include <http/rest/RestConsole.hpp>
#include <processing/Encapsulation.h>
#include <processing/PacketBuilder.hpp>

#include "mocks/MockFileSystem.hpp"
#include "mocks/MockInterface.hpp"

namespace
{
// Carries frames between the two routers' interfaces on a thread of its own, so a send never runs the receiver inside
// the sender's call stack.
class Wire
{
public:
    Wire() : worker([this] { run(); }) {}

    ~Wire()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        cv.notify_all();
        worker.join();
    }

    // Finishes @p pkt the way the real egress path does, then hands a copy to @p to.
    void send(interface::MockInterface& to, processing::PacketBuilder& pkt, uint64_t mac = 0)
    {
        if (!processing::encapsulate(pkt)) return;
        if (mac) utils::write<uint64_t, 6>(pkt.getBuffer(), mac);
        std::vector<uint8_t> frame(pkt.getBuffer(), pkt.getBuffer() + pkt.bufferOffset);
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopping) return;
            queue.emplace_back(&to, std::move(frame));
        }
        cv.notify_one();
    }

private:
    void run()
    {
        utils::RCU::registerThread();
        std::unique_lock<std::mutex> lock(mutex);
        while (true)
        {
            cv.wait(lock, [this] { return stopping || !queue.empty(); });
            if (stopping) break;
            auto [to, frame] = std::move(queue.front());
            queue.pop_front();
            lock.unlock();
            to->processIngress(frame.data(), frame.size());
            lock.lock();
        }
        utils::RCU::unregisterThread();
    }

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::pair<interface::MockInterface*, std::vector<uint8_t>>> queue;
    bool stopping = false;
    std::thread worker;
};
}

// Two complete routers in one process, their interfaces cabled to each other. Nothing here puts a row into a stat: the
// protocols form the adjacency themselves from the packets they exchange, and the CLI reads what they published.
class Internal_CliLiveTest : public ::testing::Test
{
protected:
    struct Router
    {
        std::string bin;
        std::unique_ptr<command::Manager> commands;
        std::unique_ptr<core::Global> global;
        interface::MockInterface* iface = nullptr;
        rest::RestConsole console;
        cli::CliSession* session = nullptr;
        uint32_t ip = 0;
        uint64_t mac = 0;

        std::string run(const std::string& line, bool* accepted = nullptr)
        {
            const bool ok = session->run(line);
            if (accepted) *accepted = ok;
            return console.take();
        }
    };

    static testing::NiceMock<cli::MockFileSystem>* fs;
    Router a, b;
    std::unique_ptr<Wire> wire;

    static void SetUpTestSuite()
    {
        utils::RCU::registerThread();
        fs = new testing::NiceMock<cli::MockFileSystem>();
    }

    static void TearDownTestSuite()
    {
        delete fs;
        utils::RCU::unregisterThread();
    }

    void build(Router& r, const std::string& tag, uint32_t ip, uint64_t mac)
    {
        r.bin = (std::filesystem::temp_directory_path() / ("cli-live-" + tag + "-" + std::to_string(::getpid()) + ".bin")).string();
        r.commands = std::make_unique<command::Manager>(COMMAND_TREE, SHOW_FORMATS, r.bin);

        core::GlobalProperties props(*fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);
        props.tree = &r.commands->tree();
        props.formats = &r.commands->formats();
        r.global = std::make_unique<core::Global>(props);

        hardware::HwIfaceInfo hw = defaultHwInfo;
        hw.mac = mac;
        r.iface = new interface::MockInterface(*r.global, interface::InterfaceType::GIGABIT_ETHERNET, hw, 1.0f);
        r.iface->enableIPs();
        r.iface->enableShutdown();
        r.ip = ip;
        r.mac = mac;
        r.iface->setIPv4({ip, 24, true}, false);

        r.session = r.global->engine->createHeadlessSession(r.console);
        r.run("enable");
    }

    // Cables the two interfaces together and teaches each side the other's address.
    void cable()
    {
        wire = std::make_unique<Wire>();
        auto attach = [this](Router& from, Router& to) {
            EXPECT_CALL(*from.iface, enqueuePacket(::testing::_)).WillRepeatedly(::testing::Invoke(
                [this, &to](processing::PacketBuilder& pkt) { wire->send(*to.iface, pkt); }));
            EXPECT_CALL(*from.iface, enqueuePacket(::testing::_, ::testing::_)).WillRepeatedly(::testing::Invoke(
                [this, &to](processing::PacketBuilder& pkt, uint64_t mac) { wire->send(*to.iface, pkt, mac); }));
            from.iface->arp.addArpEntry(types::IPv4Address{to.ip}, types::Mac{to.mac});
        };
        attach(a, b);
        attach(b, a);
    }

    void SetUp() override
    {
        build(a, "a", 0xC0A80101, 0x020000000001);
        build(b, "b", 0xC0A80102, 0x020000000002);
        cable();
    }

    void TearDown() override
    {
        for (Router* r : {&a, &b})
            r->iface->blockEnqueues();
        for (Router* r : {&a, &b})
            r->global->engine->destroySession(r->session);
        wire.reset();
        // The protocols hold the interface, so it leaves the router (firing their interface-down handling) before it is deleted.
        for (Router* r : {&a, &b})
            r->global->getRoutingInstance(DEFAULT_VRF)->getInterfaceManager().remove(r->iface->configs.key);
        for (Router* r : {&a, &b})
        {
            delete r->iface;
            r->global.reset();
            r->commands.reset();
            std::error_code ec;
            std::filesystem::remove(r->bin, ec);
        }
    }

    static bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

    // Polls @p line on @p r until its output holds @p part, or the time runs out; returns the last output.
    std::string waitFor(Router& r, const std::string& line, const std::string& part, std::chrono::seconds limit)
    {
        const auto until = std::chrono::steady_clock::now() + limit;
        std::string out;
        while (std::chrono::steady_clock::now() < until)
        {
            out = r.run(line);
            if (contains(out, part)) return out;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        return out;
    }
};

testing::NiceMock<cli::MockFileSystem>* Internal_CliLiveTest::fs = nullptr;

#define CONFIGURE_ON(router, ...) \
    for (const char* line : {__VA_ARGS__}) { bool ok = false; (router).run(line, &ok); ASSERT_TRUE(ok) << "refused: " << line; }

TEST_F(Internal_CliLiveTest, TwoEigrpRoutersFormAnAdjacencyAndTheCliShowsIt)
{
    for (Router* r : {&a, &b})
    {
        CONFIGURE_ON(*r, "configure terminal", "router eigrp 1", "address-family ipv4", "af-interface gigabitethernet 1",
                     "exit", "exit-address-family", "end");
    }

    const std::string fromA = waitFor(a, "show eigrp ipv4 1 neighbors", "192.168.1.2", std::chrono::seconds(40));
    const std::string fromB = waitFor(b, "show eigrp ipv4 1 neighbors", "192.168.1.1", std::chrono::seconds(40));
    std::cerr << "A:\n" << fromA << "B:\n" << fromB;

    EXPECT_TRUE(contains(fromA, "EIGRP-IPv4 VR(default) Address-Family Neighbors for AS(1)")) << fromA;
    EXPECT_TRUE(contains(fromA, "192.168.1.2")) << fromA;
    EXPECT_TRUE(contains(fromA, "GigabitEthernet 1")) << fromA;
    EXPECT_FALSE(contains(fromA, "No EIGRP neighbors")) << fromA;
    EXPECT_TRUE(contains(fromB, "192.168.1.1")) << fromB;

    const std::string interfaces = a.run("show eigrp ipv4 1 interfaces");
    std::cerr << "A interfaces:\n" << interfaces;
    EXPECT_TRUE(contains(interfaces, "GigabitEthernet 1")) << interfaces;
    EXPECT_FALSE(contains(interfaces, "No EIGRP interfaces")) << interfaces;

    // The un-numbered form reaches the same process.
    EXPECT_TRUE(contains(a.run("show eigrp ipv4 neighbors"), "192.168.1.2"));

    // `show ip protocols` asks every process through the registry's owned lists and each describes itself.
    const std::string protocols = a.run("show ip protocols");
    std::cerr << "A protocols (eigrp):\n" << protocols;
    EXPECT_TRUE(contains(protocols, "Routing Protocol is \"eigrp 1\"")) << protocols;
    EXPECT_TRUE(contains(protocols, "192.168.1.1")) << protocols;

    // The topology table holds the connected prefix, with the router id the process runs under.
    const std::string topology = a.run("show eigrp ipv4 1 topology");
    std::cerr << "A topology:\n" << topology;
    EXPECT_TRUE(contains(topology, "Topology Table for AS(1)/ID(")) << topology;
    EXPECT_TRUE(contains(topology, "Codes: P - Passive")) << topology;
    EXPECT_TRUE(contains(topology, "192.168.1.0/24")) << topology;
    EXPECT_TRUE(contains(topology, "via Connected")) << topology;
    EXPECT_FALSE(contains(topology, "Invalid")) << topology;
}

TEST_F(Internal_CliLiveTest, TwoOspfRoutersReachFullAndTheCliShowsThem)
{
    for (Router* r : {&a, &b})
        CONFIGURE_ON(*r, "configure terminal", "router ospf 1", "network 192.168.1.0/24 area 0", "exit",
                     "interface gigabitethernet 1", "ip ospf network point-to-point", "end");
    // Only router A sets a priority; router B can see it only if the setting reached A's protocol and its Hellos.
    CONFIGURE_ON(a, "configure terminal", "interface gigabitethernet 1", "ip ospf priority 5", "end");

    // Hello, the database exchange, and the request/update step all run between the two stacks.
    const std::string fromA = waitFor(a, "show ip ospf 1 neighbors", "FULL", std::chrono::seconds(90));
    const std::string fromB = waitFor(b, "show ip ospf 1 neighbors", "FULL", std::chrono::seconds(90));
    std::cerr << "A:\n" << fromA << "B:\n" << fromB;

    // The router ids come from each router's own interface address, and the rows from what the two exchanged.
    EXPECT_TRUE(contains(fromA, "Neighbors for Process 1 (Router ID 192.168.1.1)")) << fromA;
    EXPECT_TRUE(contains(fromA, "192.168.1.2")) << fromA;
    EXPECT_TRUE(contains(fromA, "FULL")) << fromA;
    EXPECT_TRUE(contains(fromA, "GigabitEthernet 1")) << fromA;
    EXPECT_TRUE(contains(fromA, "1500")) << fromA;
    EXPECT_FALSE(contains(fromA, "No OSPF neighbors")) << fromA;
    EXPECT_TRUE(contains(fromB, "Neighbors for Process 1 (Router ID 192.168.1.2)")) << fromB;
    EXPECT_TRUE(contains(fromB, "192.168.1.1")) << fromB;
    EXPECT_TRUE(contains(fromB, "FULL")) << fromB;

    // The higher router id is the master of the database exchange, the other the slave.
    EXPECT_TRUE(contains(fromA, "SLAVE")) << fromA;
    EXPECT_TRUE(contains(fromB, "MASTER")) << fromB;

    const std::string interfaces = a.run("show ip ospf 1 interfaces");
    std::cerr << "A interfaces:\n" << interfaces;
    EXPECT_TRUE(contains(interfaces, "192.168.1.1/24")) << interfaces;
    EXPECT_FALSE(contains(interfaces, "No OSPF interfaces")) << interfaces;

    // What the interface commands set is what the protocol runs and what the CLI reports.
    EXPECT_TRUE(contains(interfaces, "POINT_TO_POINT")) << interfaces;
    const std::string config = a.run("show running-config");
    EXPECT_TRUE(contains(config, "ip ospf priority 5")) << config;
    EXPECT_TRUE(contains(config, "ip ospf network point-to-point")) << config;

    // The un-numbered Cisco spelling reaches the same process.
    EXPECT_TRUE(contains(a.run("show ip ospf neighbor"), "192.168.1.2"));

    // The neighbor and interface lists cannot narrow to one interface, so naming one is refused, not answered with all.
    const std::string narrowed = a.run("show ip ospf neighbor gigabitethernet 1");
    EXPECT_TRUE(contains(narrowed, "not supported by this router")) << narrowed;
    EXPECT_FALSE(contains(narrowed, "192.168.1.2")) << narrowed;
    EXPECT_TRUE(contains(a.run("show ip ospf interface gi 1"), "not supported by this router"));
    EXPECT_TRUE(contains(a.run("show ip ospf 1 neighbor"), "192.168.1.2")); // No false refusal for a process number.

    // The interface and ARP shows read the same live routers: each interface with its own state, the peer from the wire.
    const std::string brief = a.run("show ip interface brief");
    std::cerr << "A brief:\n" << brief;
    EXPECT_TRUE(contains(brief, "GigabitEthernet 1")) << brief;
    EXPECT_TRUE(contains(brief, "192.168.1.1")) << brief;
    EXPECT_TRUE(contains(brief, "default")) << brief;
    EXPECT_FALSE(contains(brief, "Active")) << brief;   // The version show's package status.
    EXPECT_FALSE(contains(brief, "Internet")) << brief; // The ARP show's protocol column.

    const std::string detail = a.run("show interfaces");
    EXPECT_TRUE(contains(detail, "GigabitEthernet 1 is ")) << detail;
    EXPECT_TRUE(contains(detail, "Internet address is 192.168.1.1/24")) << detail;
    EXPECT_TRUE(contains(detail, "1500 bytes")) << detail;

    const std::string arp = a.run("show arp");
    std::cerr << "A arp:\n" << arp;
    EXPECT_TRUE(contains(arp, "192.168.1.1")) << arp; // The router's own address, which never ages.
    EXPECT_TRUE(contains(arp, "192.168.1.2")) << arp; // The peer, learned from its ARP replies.
    EXPECT_TRUE(contains(arp, "GigabitEthernet 1")) << arp;
    EXPECT_EQ(arp, a.run("show ip arp"));

    // A named interface narrows the show to it; one that does not exist has nothing to show.
    EXPECT_TRUE(contains(a.run("show arp gigabitethernet 1"), "192.168.1.2"));
    EXPECT_TRUE(contains(a.run("show arp gi 1"), "192.168.1.2"));
    const std::string other = a.run("show arp gigabitethernet 7");
    EXPECT_FALSE(contains(other, "192.168.1.2")) << other;
    EXPECT_TRUE(contains(other, "ARP table is empty")) << other;
    EXPECT_FALSE(contains(a.run("show interfaces gigabitethernet 7"), "GigabitEthernet 1 is")) ;
    EXPECT_TRUE(contains(a.run("show interfaces gigabitethernet 1"), "GigabitEthernet 1 is"));

    // Once FULL, both routers hold each other's Router LSAs, listed by area and type.
    const std::string database = a.run("show ip ospf database");
    std::cerr << "A database:\n" << database;
    EXPECT_TRUE(contains(database, "OSPF Router with ID (192.168.1.1) (Process ID 1)")) << database;
    EXPECT_TRUE(contains(database, "Router Link States (Area 0.0.0.0)")) << database;
    EXPECT_TRUE(contains(database, "Advertising Router")) << database;
    EXPECT_TRUE(contains(database, "192.168.1.2")) << database; // The peer's LSA.
    const std::string routerOnly = a.run("show ip ospf database router");
    EXPECT_TRUE(contains(routerOnly, "Router Link States")) << routerOnly;
    EXPECT_FALSE(contains(routerOnly, "Net Link States")) << routerOnly;
    EXPECT_TRUE(contains(a.run("show ip ospf 1 database"), "Router Link States"));
    EXPECT_FALSE(contains(a.run("show ip ospf 9 database"), "Router Link States")); // No such process.
    // A view the router has no answer for is refused rather than answered with the whole database.
    const std::string refused = a.run("show ip ospf database self-originate");
    EXPECT_TRUE(contains(refused, "not supported by this router")) << refused;
    EXPECT_FALSE(contains(refused, "Advertising Router")) << refused;
    EXPECT_TRUE(contains(a.run("show ip ospf database router adv-router 192.168.1.1"), "not supported by this router"));
    // A link-state ID cannot be matched by a format, so naming one is refused rather than answered with the whole type.
    EXPECT_TRUE(contains(a.run("show ip ospf database router 192.168.1.1"), "not supported by this router"));

    const std::string protocols = a.run("show ip protocols");
    std::cerr << "A protocols (ospf):\n" << protocols;
    EXPECT_TRUE(contains(protocols, "Routing Protocol is \"ospf 1\"")) << protocols;
    EXPECT_TRUE(contains(protocols, "Router ID")) << protocols;
    EXPECT_TRUE(contains(protocols, "192.168.1.1")) << protocols;

    // `show interfaces description` is the same interfaces under the description table.
    const std::string descriptions = a.run("show interfaces description");
    EXPECT_TRUE(contains(descriptions, "Description")) << descriptions;
    EXPECT_TRUE(contains(descriptions, "GigabitEthernet 1")) << descriptions;
    EXPECT_FALSE(contains(descriptions, "MTU")) << descriptions;
    EXPECT_TRUE(contains(a.run("show ip route profile"), "not supported"));

    // The IPv6 brief and the VRF listing read the same live interfaces.
    const std::string v6 = a.run("show ipv6 interface brief");
    std::cerr << "A ipv6:\n" << v6;
    EXPECT_TRUE(contains(v6, "GigabitEthernet 1")) << v6;
    const std::string vrfs = a.run("show vrf");
    std::cerr << "A vrf:\n" << vrfs;
    EXPECT_TRUE(contains(vrfs, "default")) << vrfs;
    EXPECT_TRUE(contains(vrfs, "GigabitEthernet 1")) << vrfs;

    // `show ip interface` describes the interface itself; `brief` under the same node still gives the table.
    const std::string detail1 = a.run("show ip interface");
    std::cerr << "A ip interface:\n" << detail1;
    EXPECT_TRUE(contains(detail1, "GigabitEthernet 1 is up, line protocol is up")) << detail1;
    EXPECT_TRUE(contains(detail1, "Internet address is")) << detail1;
    EXPECT_TRUE(contains(detail1, "192.168.1.1/24")) << detail1;
    EXPECT_TRUE(contains(detail1, "Broadcast address is")) << detail1;
    EXPECT_TRUE(contains(detail1, "255.255.255.255")) << detail1;
    EXPECT_TRUE(contains(detail1, "ICMP redirects are never sent")) << detail1;
    EXPECT_TRUE(contains(a.run("show ip interface gigabitethernet 1"), "192.168.1.1/24"));
    EXPECT_FALSE(contains(a.run("show ip interface gigabitethernet 7"), "192.168.1.1"));
    EXPECT_TRUE(contains(a.run("show ip interface brief"), "IP-Address"));

    // An output filter cuts the lines of a protocol show too.
    const std::string filtered = a.run("show arp | exclude 192.168.1.1");
    EXPECT_TRUE(contains(filtered, "192.168.1.2")) << filtered;
    EXPECT_FALSE(contains(filtered, "192.168.1.1 ")) << filtered;
}
