// CliTreeTest.cpp

#include <gtest/gtest.h>

#include <cassert>
#include <cli/execution/Executor.hpp>
#include <cli/modes/Context.hpp>
#include <cli/session/Token.hpp>
#include <cli/session/TreeNavigator.hpp>
#include <command/tree/CommandTree.h>
#include <command/tree/TreeCompiler.h>
#include <command/tree/nodes/Command.h>
#include <command/tree/nodes/ModeEntry.h>
#include <command/tree/nodes/GrammarKeys.h>
#include <registry/config/ConfigFieldResolver.hpp>
#include <registry/action/ActionFieldResolver.hpp>
#include <utils/text/Json.hpp>

#include <atomic>
#include <filesystem>
#include <functional>
#include <fstream>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

namespace
{
class TempGrammarDir
{
public:
    TempGrammarDir()
    {
        static std::atomic<unsigned> counter{0};
        dir = std::filesystem::temp_directory_path()
            / ("cmdtree-test-" + std::to_string(::getpid())
               + "-" + std::to_string(counter++));
        std::filesystem::create_directories(dir);
    }

    ~TempGrammarDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    TempGrammarDir(const TempGrammarDir&) = delete;
    TempGrammarDir& operator=(const TempGrammarDir&) = delete;

    void write(const std::string& stem, const std::string& text) const
    {
        std::ofstream out(dir / (stem + ".json"));
        out << text;
    }

    std::string path() const { return dir.string(); }

private:
    std::filesystem::path dir;
};

cli::tree::CommandTree buildCommands(const std::string& commandsArray)
{
    TempGrammarDir dir;
    dir.write("Mode0",
        "{\n  \"prompt\": \"(config-router)#\",\n"
        "  \"commands\": " + commandsArray + "\n}");
    return cli::tree::CommandTree(cli::tree::compiler::flattenDir(dir.path()));
}

constexpr const char* DISTRIBUTE_GRAMMAR = R"([
    { "name": "distribute-list", "description": "",
      "subcommands": [
        { "name": "WORD", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::filterList",
          "subcommands": [
            { "name": "acl", "description": "",
              "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
              "enum": "PolicyDistributeListType::ACL",
              "subcommands": [
                { "name": "<cr>", "description": "" },
                { "name": "max-event-log-size", "description": "",
                  "subcommands": [
                    { "name": "<1-4294967295>", "description": "",
                      "config": "Eigrp::MAX_EVENT_LOG_SIZE",
                      "subcommands": [ { "name": "<cr>", "description": "" } ] }
                  ] }
              ] },
            { "name": "route-map", "description": "",
              "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
              "enum": "PolicyDistributeListType::ROUTE_MAP",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
      ] }
])";

class Line
{
public:
    void push(std::string_view word, cli::tree::Command node) { nodes.push_back(node); words.push_back(word); }

    void pushCr(cli::tree::Command cr) { push("<cr>", cr); }

    std::span<cli::Token> tokens()
    {
        toks.clear();
        for (size_t i = 0; i < words.size(); ++i)
            toks.emplace_back(words[i], nodes[i]);
        return std::span<cli::Token>(toks);
    }

private:
    std::vector<cli::tree::Command>          nodes;
    std::vector<std::string_view> words;
    std::vector<cli::Token>            toks;
};

template <typename Registry>
struct BasicFixture
{
    explicit BasicFixture(const std::string& grammar)
        : tree(buildCommands(grammar)),
          ctx(*static_cast<cli::CliSession*>(nullptr), static_cast<void*>(&reg)),
          nav(tree, ctx),
          exec(nav, ctx)
    {}

    cli::tree::Command root() { return tree.modeEntry(0).commands(); }
    cli::tree::Command cmd(size_t i) { return tree.modeEntry(0).commands().at(i); }

    Registry             reg;
    cli::tree::CommandTree          tree;
    cli::Context          ctx;
    cli::TreeNavigator        nav;
    cli::execution::Executor  exec;
};

using Fixture     = BasicFixture<config::EigrpRegistry>;
using OspfFixture = BasicFixture<config::OspfRegistry>;

std::vector<config::PolicyDistributeList> entriesOf(config::EigrpRegistry& reg)
{
    std::vector<config::PolicyDistributeList> out = 
        reg.get<&config::EigrpRegistry::DISTRIBUTE_LIST_IN>().get();
    return out;
}

std::string rawValueOf(const std::string& json, size_t colon)
{
    size_t i = json.find_first_not_of(" \t\r\n", colon + 1);
    if (i == std::string::npos)
        throw std::runtime_error("grammar literal: key has no value");

    const size_t start = i;
    int depth = 0;
    bool inStr = false;

    for (; i < json.size(); ++i)
    {
        const char c = json[i];
        if (inStr)
        {
            if (c == '\\') ++i;
            else if (c == '"') inStr = false;
            continue;
        }
        if (c == '"') { inStr = true; continue; }
        if (c == '[' || c == '{') ++depth;
        else if (c == ']' || c == '}')
        {
            if (--depth == 0) return json.substr(start, i - start + 1);
            if (depth < 0) break;
        }
    }
    throw std::runtime_error("grammar literal: unterminated value");
}

void explode(const std::string& json, const TempGrammarDir& out)
{
    ::utils::json::JsonNode dom = ::utils::json::parse(json);

    if (dom.type != ::utils::json::JsonNode::OBJECT)
    {
        out.write("Grammar", json);
        return;
    }

    size_t nth = 0;
    size_t cursor = 0;

    for (const ::utils::json::JsonNode& child : dom.children)
    {
        // Locate this key in the source so its value can be lifted verbatim.
        const std::string quoted = '"' + child.name + '"';
        const size_t at = json.find(quoted, cursor);
        if (at == std::string::npos)
            throw std::runtime_error("grammar literal: lost key " + child.name);

        const size_t colon = json.find(':', at + quoted.size());
        if (colon == std::string::npos)
            throw std::runtime_error("grammar literal: key without colon");

        const std::string value = rawValueOf(json, colon);
        cursor = colon + value.size();

        if (child.name == std::string(cli::tree::KEY_VARIABLES))
        {
            out.write(std::string(cli::tree::VARIABLES_STEM), value);
            continue;
        }

        out.write("Mode" + std::to_string(nth++),
                  "{\n  \"" + std::string(cli::tree::KEY_PROMPT) + "\": \"" + child.name
                  + "\",\n  \"" + std::string(cli::tree::KEY_COMMANDS) + "\": " + value + "\n}");
    }
}

// Builds a tree from a JSON literal so each case states its own grammar.
cli::tree::CommandTree build(const std::string& json)
{
    TempGrammarDir dir;
    explode(json, dir);
    return cli::tree::CommandTree(cli::tree::compiler::flattenDir(dir.path()));
}

// The flattened bytes for a grammar literal, for cases that read the buffer.
std::vector<std::byte> flattenLiteral(const std::string& json)
{
    TempGrammarDir dir;
    explode(json, dir);
    return cli::tree::compiler::flattenDir(dir.path());
}

std::vector<std::byte> flattenCommands(const std::string& commandsArray)
{
    TempGrammarDir dir;
    dir.write("Mode0",
        "{\n  \"prompt\": \"(config-router)#\",\n"
        "  \"commands\": " + commandsArray + "\n}");
    return cli::tree::compiler::flattenDir(dir.path());
}

cli::tree::CommandTree buildWithVariables(const std::string& commandsArray,
                               const std::string& variablesObject)
{
    TempGrammarDir dir;
    dir.write("variables", variablesObject);
    dir.write("Mode0",
        "{\n  \"prompt\": \"(config-router)#\",\n"
        "  \"commands\": " + commandsArray + "\n}");
    return cli::tree::CommandTree(cli::tree::compiler::flattenDir(dir.path()));
}

cli::tree::Command commandAt(const cli::tree::CommandTree& t, size_t i)
{
    return t.modeEntry(0).commands().at(i);
}

// Children are sorted by name with <cr> last, so a test finds a child by name rather than by where the grammar listed it.
cli::tree::Command childNamed(const cli::tree::Command& c, std::string_view name)
{
    for (size_t i = 0; i < c.size(); ++i)
        if (c.at(i).name() == name) return c.at(i);
    throw std::runtime_error("no child named '" + std::string(name) + "'");
}

cli::tree::Command commandNamed(const cli::tree::CommandTree& t, std::string_view name)
{
    return childNamed(t.modeEntry(0).commands(), name);
}

constexpr uint16_t ospfAreaRegistryId()
{
    return config::registryIdV<config::OspfAreaRegistry>;
}

constexpr const char* AREA_GRAMMAR = R"([
    { "name": "area", "description": "",
      "subcommands": [
        { "name": "<0-4294967295>", "description": "",
          "traverse": "Ospf::AREA_CONFIGS",
          "subcommands": [
            { "name": "filter-list", "description": "",
              "subcommands": [
                { "name": "prefix", "description": "",
                  "subcommands": [
                    { "name": "WORD", "description": "", "deferred": "FL",
                      "subcommands": [
                        { "name": "in", "description": "",
                          "config": "OspfArea::FILTER_LIST_IN", "resolver": "FL",
                          "subcommands": [
                            { "name": "<cr>", "description": "" }
                          ] },
                        { "name": "out", "description": "",
                          "config": "OspfArea::FILTER_LIST_OUT", "resolver": "FL",
                          "subcommands": [
                            { "name": "<cr>", "description": "" }
                          ] }
                      ] }
                  ] }
              ] },
            { "name": "<cr>", "description": "" }
          ] }
      ] }
])";

config::OspfAreaRegistry& areaAt(config::OspfRegistry& reg, uint32_t id)
{
    config::OspfAreaRegistry* area = reg.get<&config::OspfRegistry::AREA_CONFIGS>().emplaceBack(id);
    assert(area && "emplaceBack rejected the area id");
    return *area;
}

size_t areaCount(config::OspfRegistry& reg)
{
    return reg.get<&config::OspfRegistry::AREA_CONFIGS>().get().size();
}
}

class Internal_CliTreeTest : public ::testing::Test {};

// MODE ENTRIES

TEST_F(Internal_CliTreeTest, PlainModeHoldsCommandsDirectly)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [
            { "name": "hostname", "description": "Set hostname" },
            { "name": "interface", "description": "" }
        ]
    })");

    ASSERT_EQ(t.modeCount(), 1u);
    cli::tree::ModeEntry e = t.modeEntry(0);
    EXPECT_EQ(e.name(), "(config)#");
    EXPECT_EQ(e.subName(), "");
    EXPECT_FALSE(e.hasSubMode());
    EXPECT_EQ(e.size(), 2u);
}

TEST_F(Internal_CliTreeTest, SubModesBecomeOneEntryEach)
{
    cli::tree::CommandTree t = build(R"({
        "(config-if)#": [{
            "ethernet": [ { "name": "shutdown", "description": "" } ],
            "Vlan":     [ { "name": "mtu", "description": "" }, { "name": "name", "description": "" } ]
        }]
    })");

    ASSERT_EQ(t.modeCount(), 2u);

    cli::tree::ModeEntry a = t.modeEntry(0);
    EXPECT_EQ(a.name(), "(config-if)#");
    EXPECT_EQ(a.subName(), "ethernet");
    EXPECT_TRUE(a.hasSubMode());
    EXPECT_EQ(a.size(), 1u);

    cli::tree::ModeEntry b = t.modeEntry(1);
    EXPECT_EQ(b.name(), "(config-if)#");
    EXPECT_EQ(b.subName(), "Vlan");
    EXPECT_EQ(b.size(), 2u);
}

TEST_F(Internal_CliTreeTest, SubModeNameWithDashRoundTrips)
{
    cli::tree::CommandTree t = build(R"({
        "(config-if)#": [{ "Virtual-Template": [ { "name": "exit", "description": "" } ] }]
    })");

    ASSERT_EQ(t.modeCount(), 1u);
    EXPECT_EQ(t.modeEntry(0).name(), "(config-if)#");
    EXPECT_EQ(t.modeEntry(0).subName(), "Virtual-Template");
}

TEST_F(Internal_CliTreeTest, VariablesKeyIsNotAMode)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [ { "name": "hostname", "description": "" } ],
        "VARIABLES": { "WORD": [ "a", "b" ] }
    })");

    ASSERT_EQ(t.modeCount(), 1u);
    EXPECT_EQ(t.modeEntry(0).name(), "(config)#");
}

TEST_F(Internal_CliTreeTest, NestedSubModesAreRejected)
{
    EXPECT_THROW(build(R"({
        "(config-router-af)#": [{ "eigrp": [{ "ipv4": [ { "name": "network", "description": "" } ] }] }]
    })"), std::runtime_error);
}

// LOOKUP

TEST_F(Internal_CliTreeTest, FindModeMatchesModeAndSubMode)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#":    [ { "name": "hostname", "description": "" } ],
        "(config-if)#": [{
            "ethernet": [ { "name": "shutdown", "description": "" } ],
            "Vlan":     [ { "name": "mtu", "description": "" } ]
        }]
    })");

    EXPECT_EQ(t.findMode("(config)#"), 0u);
    EXPECT_EQ(t.findMode("(config-if)#", "Vlan"), 2u);

    EXPECT_EQ(t.findMode("(config-if)#"), cli::tree::CommandTree::NPOS);
    EXPECT_EQ(t.findMode("(config)#", "Vlan"), cli::tree::CommandTree::NPOS);
    EXPECT_EQ(t.findMode("nope"), cli::tree::CommandTree::NPOS);
}

// COMMANDS

TEST_F(Internal_CliTreeTest, CommandsExposeNameAndDescription)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [
            { "name": "hostname", "description": "Set hostname" },
            { "name": "bare", "description": "" }
        ]
    })");

    cli::tree::Command c = t.modeEntry(0).commands();
    ASSERT_EQ(c.size(), 2u);
    EXPECT_EQ(childNamed(c, "hostname").desc(), "Set hostname");
    EXPECT_EQ(childNamed(c, "bare").desc(), "");
}

TEST_F(Internal_CliTreeTest, SubcommandsNestToArbitraryDepth)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [{
            "name": "ip", "description": "",
            "subcommands": [{
                "name": "route", "description": "",
                "subcommands": [ { "name": "A.B.C.D", "description": "Prefix" } ]
            }]
        }]
    })");

    cli::tree::Command root = t.modeEntry(0).commands();
    ASSERT_EQ(root.size(), 1u);
    cli::tree::Command ip = root.at(0);
    EXPECT_EQ(ip.name(), "ip");

    ASSERT_EQ(ip.size(), 1u);
    cli::tree::Command route = ip.at(0);
    EXPECT_EQ(route.name(), "route");

    ASSERT_EQ(route.size(), 1u);
    EXPECT_EQ(route.at(0).name(), "A.B.C.D");
    EXPECT_EQ(route.at(0).desc(), "Prefix");
    EXPECT_EQ(route.at(0).size(), 0u);
}

TEST_F(Internal_CliTreeTest, FindLocatesSubcommandByName)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [
            { "name": "hostname", "description": "" },
            { "name": "interface", "description": "" },
            { "name": "router", "description": "" }
        ]
    })");

    cli::tree::Command c = t.modeEntry(0).commands();
    EXPECT_EQ(c.find("interface"), 1u);
    EXPECT_EQ(c.find("router"), 2u);
    EXPECT_EQ(c.find("absent"), cli::tree::Command::NPOS);
}

// FLAGS

TEST_F(Internal_CliTreeTest, PropertiesBecomeFlags)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [
            { "name": "a", "description": "", "properties": [ "negate", "recursive" ] },
            { "name": "b", "description": "" },
            { "name": "c", "description": "", "properties": [ "recurse" ] }
        ]
    })");

    cli::tree::Command c = t.modeEntry(0).commands();
    EXPECT_TRUE(c.at(0).node().has(cli::tree::CommandNode::NEGATE));
    EXPECT_TRUE(c.at(0).node().has(cli::tree::CommandNode::RECURSIVE));
    EXPECT_FALSE(c.at(0).node().has(cli::tree::CommandNode::NEGATE_ALL));
    EXPECT_FALSE(c.at(1).node().has(cli::tree::CommandNode::NEGATE));

    cli::tree::Command recurse = c.at(c.find("c"));
    EXPECT_TRUE(recurse.node().has(cli::tree::CommandNode::RECURSE));
    EXPECT_FALSE(recurse.node().has(cli::tree::CommandNode::RECURSIVE));
    EXPECT_FALSE(c.at(0).node().has(cli::tree::CommandNode::RECURSE));
}

// SUPPORT

TEST_F(Internal_CliTreeTest, LeafWithConfigIsSupported)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "mtu", "description": "",
          "subcommands": [
            { "name": "<68-65535>", "description": "", "config": "Eigrp::MAX_EVENT_LOG_SIZE" }
          ] }
    ])");

    cli::tree::Command mtu = commandAt(t, 0);
    cli::tree::Command value = mtu.at(0);

    EXPECT_TRUE(value.node().isSupported());
    EXPECT_FALSE(value.node().isPartiallySupported());

    // mtu itself binds no config, but its one child does, so it inherits full support.
    EXPECT_TRUE(mtu.node().isSupported());
    EXPECT_FALSE(mtu.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, LeafWithoutConfigIsUnsupported)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "mtu", "description": "",
          "subcommands": [
            { "name": "<68-65535>", "description": "" }
          ] }
    ])");

    cli::tree::Command mtu = commandAt(t, 0);
    cli::tree::Command value = mtu.at(0);

    EXPECT_FALSE(value.node().isSupported());
    EXPECT_FALSE(value.node().isPartiallySupported());
    EXPECT_FALSE(mtu.node().isSupported());
    EXPECT_FALSE(mtu.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, ConfigOnAnAncestorSupportsWithoutLookingFurther)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "excluded-address", "description": "",
          "subcommands": [
            { "name": "A.B.C.D", "description": "",
              "config": "Eigrp::MAX_EVENT_LOG_SIZE",
              "subcommands": [
                { "name": "A.B.C.D", "description": "",
                  "subcommands": [
                    { "name": "<cr>", "description": "" }
                  ] }
              ] }
          ] }
    ])");

    cli::tree::Command excludedAddress = commandAt(t, 0);
    cli::tree::Command ip = excludedAddress.at(0);

    EXPECT_TRUE(ip.node().isSupported());
    EXPECT_FALSE(ip.node().isPartiallySupported());
    EXPECT_TRUE(excludedAddress.node().isSupported());
}

TEST_F(Internal_CliTreeTest, BranchNeedsOnlyOneSupportedChildToBeFullySupported)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "ip", "description": "",
          "subcommands": [
            { "name": "address", "description": "",
              "subcommands": [
                { "name": "A.B.C.D", "description": "", "config": "Eigrp::MAX_EVENT_LOG_SIZE" }
              ] },
            { "name": "mtu", "description": "",
              "subcommands": [
                { "name": "<68-65535>", "description": "" }
              ] }
          ] }
    ])");

    cli::tree::Command ip = commandAt(t, 0);
    cli::tree::Command address = ip.at(0);
    cli::tree::Command mtu = ip.at(1);

    EXPECT_TRUE(address.node().isSupported());
    EXPECT_FALSE(mtu.node().isSupported());
    EXPECT_FALSE(mtu.node().isPartiallySupported());

    // ip has one supported branch and one unsupported branch: partial, not full.
    EXPECT_FALSE(ip.node().isSupported());
    EXPECT_TRUE(ip.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, BranchWithEverySupportedChildIsFullySupported)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "ip", "description": "",
          "subcommands": [
            { "name": "address", "description": "",
              "subcommands": [
                { "name": "A.B.C.D", "description": "", "config": "Eigrp::MAX_EVENT_LOG_SIZE" }
              ] },
            { "name": "mtu", "description": "",
              "subcommands": [
                { "name": "<68-65535>", "description": "", "config": "Eigrp::MAX_EVENT_LOG_SIZE" }
              ] }
          ] }
    ])");

    cli::tree::Command ip = commandAt(t, 0);
    EXPECT_TRUE(ip.node().isSupported());
    EXPECT_FALSE(ip.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, BranchWithNoSupportedChildIsUnsupported)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "ip", "description": "",
          "subcommands": [
            { "name": "address", "description": "",
              "subcommands": [ { "name": "A.B.C.D", "description": "" } ] },
            { "name": "mtu", "description": "",
              "subcommands": [ { "name": "<68-65535>", "description": "" } ] }
          ] }
    ])");

    cli::tree::Command ip = commandAt(t, 0);
    EXPECT_FALSE(ip.node().isSupported());
    EXPECT_FALSE(ip.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, PartialSupportPropagatesUpThroughANonBranchingParent)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "router", "description": "",
          "subcommands": [
            { "name": "ip", "description": "",
              "subcommands": [
                { "name": "address", "description": "",
                  "subcommands": [
                    { "name": "A.B.C.D", "description": "", "config": "Eigrp::MAX_EVENT_LOG_SIZE" }
                  ] },
                { "name": "mtu", "description": "",
                  "subcommands": [ { "name": "<68-65535>", "description": "" } ] }
              ] }
          ] }
    ])");

    cli::tree::Command router = commandAt(t, 0);
    cli::tree::Command ip = router.at(0);

    EXPECT_TRUE(ip.node().isPartiallySupported());
    EXPECT_FALSE(router.node().isSupported());
    EXPECT_TRUE(router.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, RealDistributeListGrammarIsFullySupported)
{
    cli::tree::CommandTree t = buildCommands(DISTRIBUTE_GRAMMAR);

    cli::tree::Command distributeList = commandAt(t, 0);
    EXPECT_TRUE(distributeList.node().isSupported());
    EXPECT_FALSE(distributeList.node().isPartiallySupported());
}

TEST_F(Internal_CliTreeTest, UnknownPropertyIsRejected)
{
    EXPECT_THROW(build(R"({
        "(config)#": [ { "name": "a", "description": "", "properties": [ "not_a_property" ] } ]
    })"), std::runtime_error);
}

// MALFORMED INPUT

TEST_F(Internal_CliTreeTest, DocumentRootMustBeAnObject)
{
    EXPECT_THROW(build(R"([ { "name": "hostname", "description": "" } ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, CommandWithoutNameIsRejected)
{
    EXPECT_THROW(build(R"({
        "(config)#": [ { "description": "no name here" } ]
    })"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, OutOfRangeAccessThrows)
{
    cli::tree::CommandTree t = build(R"({ "(config)#": [ { "name": "hostname", "description": "" } ] })");
    EXPECT_THROW(t.modeEntry(1), std::runtime_error);
    EXPECT_THROW(t.modeEntry(0).commands().at(1), std::runtime_error);
}

// ROUND TRIP

TEST_F(Internal_CliTreeTest, SerializedBufferReadsBackIdentically)
{
    const std::string json = R"({
        "(config)#":    [ { "name": "hostname", "description": "Set hostname" } ],
        "(config-if)#": [{ "ethernet": [ { "name": "shutdown", "description": "" } ] }]
    })";

    std::vector<std::byte> bytes = flattenLiteral(json);

    cli::tree::CommandTree t{std::vector<std::byte>(bytes)};
    ASSERT_EQ(t.modeCount(), 2u);
    EXPECT_EQ(t.modeEntry(0).name(), "(config)#");
    EXPECT_EQ(t.modeEntry(0).commands().at(0).desc(), "Set hostname");
    EXPECT_EQ(t.modeEntry(1).subName(), "ethernet");
    EXPECT_EQ(t.modeEntry(1).commands().at(0).name(), "shutdown");
}

TEST_F(Internal_CliTreeTest, TruncatedBufferIsRejected)
{
    cli::tree::CommandTree t = build(R"({ "(config)#": [ { "name": "hostname", "description": "" } ] })");

    std::vector<std::byte> bytes =
        flattenLiteral(R"({ "(config)#": [ { "name": "hostname", "description": "" } ] })");
    bytes.resize(bytes.size() - 4);

    EXPECT_THROW(cli::tree::CommandTree(std::move(bytes)), std::runtime_error);
}

// RUNTIME PORT NUMBERING

namespace
{
constexpr const char* PORT_GRAMMAR = R"({
    "(config)#": [
        { "name": "interface", "description": "", "subcommands": [
            { "name": "GigabitEthernet", "description": "Gigabit port", "subcommands": [
                { "name": "<0>", "description": "Interface number" }
            ]},
            { "name": "FastEthernet", "description": "", "subcommands": [
                { "name": "<0>", "description": "Interface number" }
            ]}
        ]}
    ]
})";

cli::tree::Command portNode(const cli::tree::CommandTree& t, std::string_view ifaceType)
{
    cli::tree::Command iface = t.modeEntry(0).commands().at(0);
    return iface.at(iface.find(ifaceType)).at(0);
}
}

TEST_F(Internal_CliTreeTest, PortPlaceholderExpandsToConfiguredCount)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    EXPECT_EQ(portNode(t, "GigabitEthernet").name(), "<0>");

    t.applyPortCounts({{"GigabitEthernet", 10}});
    EXPECT_EQ(portNode(t, "GigabitEthernet").name(), "<0-9>");
}

TEST_F(Internal_CliTreeTest, PortPlaceholderIsNumberedPerInterfaceType)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    t.applyPortCounts({{"GigabitEthernet", 10}, {"FastEthernet", 4}});

    // Same placeholder text in the grammar, different hardware behind each.
    EXPECT_EQ(portNode(t, "GigabitEthernet").name(), "<0-9>");
    EXPECT_EQ(portNode(t, "FastEthernet").name(), "<0-3>");
}

TEST_F(Internal_CliTreeTest, UnconfiguredInterfaceTypeKeepsItsPlaceholder)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    t.applyPortCounts({{"GigabitEthernet", 10}});

    EXPECT_EQ(portNode(t, "FastEthernet").name(), "<0>");
}

TEST_F(Internal_CliTreeTest, PatchedNodeKeepsItsDescription)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    t.applyPortCounts({{"GigabitEthernet", 10}});

    EXPECT_EQ(portNode(t, "GigabitEthernet").desc(), "Interface number");
}

TEST_F(Internal_CliTreeTest, PatchingLeavesSiblingNamesIntact)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    t.applyPortCounts({{"GigabitEthernet", 10}, {"FastEthernet", 4}});

    cli::tree::Command iface = commandNamed(t, "interface");
    ASSERT_EQ(iface.size(), 2u);
    EXPECT_EQ(childNamed(iface, "GigabitEthernet").desc(), "Gigabit port");
    EXPECT_NO_THROW(childNamed(iface, "FastEthernet"));
}

TEST_F(Internal_CliTreeTest, ExistingRangeIsNotAPlaceholder)
{
    cli::tree::CommandTree t = build(R"({
        "(config)#": [
            { "name": "interface", "description": "", "subcommands": [
                { "name": "GigabitEthernet", "description": "", "subcommands": [
                    { "name": "<1-99>", "description": "Interface number" }
                ]}
            ]}
        ]
    })");

    t.applyPortCounts({{"GigabitEthernet", 10}});
    EXPECT_EQ(portNode(t, "GigabitEthernet").name(), "<1-99>");
}

TEST_F(Internal_CliTreeTest, ApplyingPortCountsTwiceIsIdempotent)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    t.applyPortCounts({{"GigabitEthernet", 10}});
    t.applyPortCounts({{"GigabitEthernet", 10}});

    EXPECT_EQ(portNode(t, "GigabitEthernet").name(), "<0-9>");
}


TEST_F(Internal_CliTreeTest, TheKeywordWritesItsEnumIntoTheEntry)
{
    Fixture f(DISTRIBUTE_GRAMMAR);

    cli::tree::Command dl   = f.cmd(0);
    cli::tree::Command word = childNamed(dl, "WORD");
    cli::tree::Command acl  = childNamed(word, "acl");

    Line line;
    line.push("distribute-list", dl);
    line.push("FILTER", word);
    line.push("acl", acl);
    line.pushCr(childNamed(acl, "<cr>"));

    ASSERT_TRUE(f.exec.execute(line.tokens()));

    const auto entries = entriesOf(f.reg);
    ASSERT_EQ(entries.size(), 1u);

    EXPECT_EQ(schema::tup::get<0>(entries[0]), config::PolicyDistributeListType::ACL);
    EXPECT_EQ(schema::tup::get<2>(entries[0]), "FILTER");
}

TEST_F(Internal_CliTreeTest, TheSiblingKeywordWritesTheOtherValue)
{
    Fixture f(DISTRIBUTE_GRAMMAR);

    cli::tree::Command dl   = f.cmd(0);
    cli::tree::Command word = childNamed(dl, "WORD");
    cli::tree::Command rm   = childNamed(word, "route-map");

    Line line;
    line.push("distribute-list", dl);
    line.push("FILTER", word);
    line.push("route-map", rm);
    line.pushCr(childNamed(rm, "<cr>"));

    ASSERT_TRUE(f.exec.execute(line.tokens()));

    const auto entries = entriesOf(f.reg);
    ASSERT_EQ(entries.size(), 1u);

    EXPECT_EQ(schema::tup::get<0>(entries[0]), config::PolicyDistributeListType::ROUTE_MAP);
}

TEST_F(Internal_CliTreeTest, TheKeywordConsumesNoTokenOfItsOwn)
{
    Fixture f(DISTRIBUTE_GRAMMAR);

    cli::tree::Command dl    = f.cmd(0);
    cli::tree::Command word  = childNamed(dl, "WORD");
    cli::tree::Command acl   = childNamed(word, "acl");
    cli::tree::Command mels  = childNamed(acl, "max-event-log-size");
    cli::tree::Command size  = childNamed(mels, "<1-4294967295>");

    Line line;
    line.push("distribute-list", dl);
    line.push("FILTER", word);
    line.push("acl", acl);
    line.push("max-event-log-size", mels);
    line.push("900", size);
    line.pushCr(childNamed(size, "<cr>"));

    ASSERT_TRUE(f.exec.execute(line.tokens()));

    const auto entries = entriesOf(f.reg);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(schema::tup::get<0>(entries[0]), config::PolicyDistributeListType::ACL);

    // The word behind the keyword reached the command it belonged to.
    EXPECT_EQ(f.reg.get<&config::EigrpRegistry::MAX_EVENT_LOG_SIZE>().load(), 900u);
}

TEST_F(Internal_CliTreeTest, DifferentEnumValuesAreDifferentEntries)
{
    Fixture f(DISTRIBUTE_GRAMMAR);

    cli::tree::Command dl   = f.cmd(0);
    cli::tree::Command word = childNamed(dl, "WORD");
    cli::tree::Command acl  = childNamed(word, "acl");
    cli::tree::Command rm   = childNamed(word, "route-map");

    Line first;
    first.push("distribute-list", dl);
    first.push("FILTER", word);
    first.push("acl", acl);
    first.pushCr(childNamed(acl, "<cr>"));
    ASSERT_TRUE(f.exec.execute(first.tokens()));

    Line second;
    second.push("distribute-list", dl);
    second.push("FILTER", word);
    second.push("route-map", rm);
    second.pushCr(childNamed(rm, "<cr>"));
    ASSERT_TRUE(f.exec.execute(second.tokens()));

    const auto entries = entriesOf(f.reg);
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_NE(schema::tup::get<0>(entries[0]), schema::tup::get<0>(entries[1]));
}

TEST_F(Internal_CliTreeTest, TheSameLineTwiceLeavesOneEntry)
{
    Fixture f(DISTRIBUTE_GRAMMAR);

    cli::tree::Command dl   = f.cmd(0);
    cli::tree::Command word = childNamed(dl, "WORD");
    cli::tree::Command acl  = childNamed(word, "acl");

    for (int i = 0; i < 2; ++i)
    {
        Line line;
        line.push("distribute-list", dl);
        line.push("FILTER", word);
        line.push("acl", acl);
        line.pushCr(childNamed(acl, "<cr>"));
        ASSERT_TRUE(f.exec.execute(line.tokens()));
    }

    EXPECT_EQ(entriesOf(f.reg).size(), 1u);
}


// GRAMMAR BINDING

// PLAIN FIELD BINDING

TEST_F(Internal_CliTreeTest, ConfigKeyBindsRegistryAndField)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "router-id", "description": "", "config": "OspfArea::AREA_TYPE" }
    ])");

    const cli::tree::Command c = commandAt(t, 0);
    const cli::tree::CommandNode& n = c.node();

    ASSERT_TRUE(n.hasConfig());
    EXPECT_EQ(n.fieldRegistryId(), ospfAreaRegistryId());
    EXPECT_EQ(n.enumIndex(), static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::AREA_TYPE>));

    // No enum or tuple key, so regExt stays unclaimed.
    EXPECT_EQ(n.regExt, cli::tree::CommandNode::REGISTRY_EXT_NONE);
    EXPECT_FALSE(n.hasEnumChange());
    EXPECT_FALSE(n.hasTuple());
}

TEST_F(Internal_CliTreeTest, UnknownRegistryIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "NoSuchRegistry::FIELD" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, UnknownFieldIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "OspfArea::NO_SUCH_FIELD" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, RegistryWithoutFieldIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "OspfArea" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, SiblingDuplicatesOfAPlainFieldAreAllowed)
{
    EXPECT_NO_THROW(buildCommands(R"([
        { "name": "a", "description": "", "config": "OspfArea::AREA_TYPE" },
        { "name": "b", "description": "", "config": "OspfArea::AREA_TYPE" }
    ])"));
}

// ENUM BINDING

TEST_F(Internal_CliTreeTest, EnumKeyResolvesToTheMemberValue)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "stub", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::STUB" }
    ])");

    const cli::tree::Command c = commandAt(t, 0);
    const cli::tree::CommandNode& n = c.node();

    ASSERT_TRUE(n.hasEnumChange());

    EXPECT_EQ(n.regExt, static_cast<uint8_t>(config::OspfAreaType::STUB));
}

TEST_F(Internal_CliTreeTest, EachMemberGetsItsOwnValue)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "normal", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::NORMAL" },
        { "name": "nssa", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::NSSA" }
    ])");

    EXPECT_EQ(commandAt(t, 0).node().regExt,
              static_cast<uint8_t>(config::OspfAreaType::NORMAL));
    EXPECT_EQ(commandAt(t, 1).node().regExt,
              static_cast<uint8_t>(config::OspfAreaType::NSSA));
}

TEST_F(Internal_CliTreeTest, EnumMembersShareOneFieldWithoutColliding)
{
    EXPECT_NO_THROW(buildCommands(R"([
        { "name": "normal", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::NORMAL" },
        { "name": "stub", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::STUB" },
        { "name": "nssa", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::NSSA" }
    ])"));
}

TEST_F(Internal_CliTreeTest, EnumNamingTheWrongTypeIsRejected)
{
    // Resolves as a member name, but of an enum this field does not hold.
    EXPECT_THROW(buildCommands(R"([
        { "name": "stub", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "Duplex::STUB" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, EnumNamingAnAbsentMemberIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::NO_SUCH_MEMBER" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, EnumNamingCountIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::COUNT" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, EnumOnANonEnumFieldIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "OspfArea::RANGE", "enum": "OspfAreaType::STUB" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, EnumWithoutAConfigKeyIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "enum": "OspfAreaType::STUB" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, EnumMustNameBothTypeAndMember)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "STUB" }
    ])"), std::runtime_error);
}

// TUPLE MEMBER BINDING

TEST_F(Internal_CliTreeTest, ThirdKeyPartResolvesATupleMember)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "cost", "description": "", "config": "OspfArea::RANGE::cost" }
    ])");

    const cli::tree::Command c = commandAt(t, 0);
    const cli::tree::CommandNode& n = c.node();

    ASSERT_TRUE(n.hasConfig());
    ASSERT_TRUE(n.hasTuple());

    EXPECT_EQ(n.enumIndex(), static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>));

    EXPECT_EQ(n.regExt, 2u);
}

TEST_F(Internal_CliTreeTest, TupleMembersResolveToTheirOwnPositions)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "prefix", "description": "", "config": "OspfArea::RANGE::prefix" },
        { "name": "not-advertise", "description": "", "config": "OspfArea::RANGE::notAdvertise" },
        { "name": "cost", "description": "", "config": "OspfArea::RANGE::cost" }
    ])");

    EXPECT_EQ(commandNamed(t, "prefix").node().regExt, 0u);
    EXPECT_EQ(commandNamed(t, "not-advertise").node().regExt, 1u);
    EXPECT_EQ(commandNamed(t, "cost").node().regExt, 2u);

    // All three name the same field; only the member differs.
    EXPECT_EQ(commandNamed(t, "prefix").node().regId, commandNamed(t, "cost").node().regId);
}

TEST_F(Internal_CliTreeTest, TupleMembersShareOneFieldWithoutColliding)
{
    EXPECT_NO_THROW(buildCommands(R"([
        { "name": "prefix", "description": "", "config": "OspfArea::RANGE::prefix" },
        { "name": "cost", "description": "", "config": "OspfArea::RANGE::cost" }
    ])"));
}

TEST_F(Internal_CliTreeTest, UnknownTupleMemberIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "OspfArea::RANGE::nosuchmember" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, TupleMemberOnANonTupleFieldIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "OspfArea::AREA_TYPE::cost" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, FourPartConfigKeyIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "OspfArea::RANGE::cost::extra" }
    ])"), std::runtime_error);
}

// CONFIGEXT IS SHARED

TEST_F(Internal_CliTreeTest, EnumAndNonEnumTupleMemberTogetherAreRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "OspfArea::RANGE::cost", "enum": "OspfAreaType::STUB" }
    ])"), std::runtime_error);
}

// ENUM VALUED TUPLE MEMBERS

TEST_F(Internal_CliTreeTest, AnEnumOnATupleMemberPacksBothIndexes)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "acl", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "PolicyDistributeListType::ACL" }
    ])");

    const cli::tree::Command c = commandAt(t, 0);
    const cli::tree::CommandNode& n = c.node();

    ASSERT_TRUE(n.hasTuple());
    ASSERT_TRUE(n.hasTupleEnum());

    EXPECT_EQ(n.enumIndex(), static_cast<uint16_t>(config::refl::fieldIndexV<config::EigrpRegistry, &config::EigrpRegistry::DISTRIBUTE_LIST_IN>));

    EXPECT_EQ(n.tupleMember(), 0u);
    EXPECT_EQ(n.tupleEnumIndex(),
              static_cast<uint8_t>(config::PolicyDistributeListType::ACL));
}

TEST_F(Internal_CliTreeTest, SiblingsOnOneMemberDifferOnlyInTheEnum)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "acl", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "PolicyDistributeListType::ACL" },
        { "name": "route-map", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "PolicyDistributeListType::ROUTE_MAP" }
    ])");

    const cli::tree::CommandNode& acl = commandAt(t, 0).node();
    const cli::tree::CommandNode& rm  = commandAt(t, 1).node();

    EXPECT_EQ(acl.regId, rm.regId);
    EXPECT_EQ(acl.tupleMember(), rm.tupleMember());

    EXPECT_EQ(rm.tupleEnumIndex(),
              static_cast<uint8_t>(config::PolicyDistributeListType::ROUTE_MAP));
    EXPECT_NE(acl.tupleEnumIndex(), rm.tupleEnumIndex());
}

TEST_F(Internal_CliTreeTest, TheEnumTypeIsCheckedAgainstTheMemberNotTheField)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "OspfAreaType::STUB" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, AnUnknownMemberOfATupleMemberEnumIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "PolicyDistributeListType::NO_SUCH_MEMBER" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, BothPackedHalvesRoundTrip)
{
    for (uint16_t member = 0; member <= cli::tree::CommandNode::TUPLE_ENUM_MAX; ++member)
    {
        for (uint16_t idx = 0; idx <= cli::tree::CommandNode::TUPLE_ENUM_MAX; ++idx)
        {
            cli::tree::CommandNode n{};
            n.flags |= cli::tree::CommandNode::TUPLE_ENUM;
            n.regExt = cli::tree::CommandNode::packTupleEnum(member, idx);

            EXPECT_EQ(n.tupleMember(), member);
            EXPECT_EQ(n.tupleEnumIndex(), idx);
        }
    }
}

TEST_F(Internal_CliTreeTest, AnEnumValuedMemberIsNotAnEnumFieldChange)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "acl", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "PolicyDistributeListType::ACL" }
    ])");

    const cli::tree::CommandNode& n = commandAt(t, 0).node();

    EXPECT_TRUE(n.hasTuple());
    EXPECT_FALSE(n.hasEnumChange());
    EXPECT_FALSE(n.hasModeChange());
}

TEST_F(Internal_CliTreeTest, TheEnumMemberSplitSurvivesSerialization)
{
    cli::tree::CommandTree t(flattenCommands(R"([
        { "name": "route-map", "description": "",
          "config": "Eigrp::DISTRIBUTE_LIST_IN::distribution",
          "enum": "PolicyDistributeListType::ROUTE_MAP" }
    ])"));

    const cli::tree::CommandNode& n = commandAt(t, 0).node();

    ASSERT_TRUE(n.hasTupleEnum());
    EXPECT_EQ(n.tupleMember(), 0u);
    EXPECT_EQ(n.tupleEnumIndex(),
              static_cast<uint8_t>(config::PolicyDistributeListType::ROUTE_MAP));
}

// ROUND TRIP

TEST_F(Internal_CliTreeTest, BindingsSurviveSerialization)
{
    const std::string grammar = R"([
        { "name": "stub", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::STUB" },
        { "name": "cost", "description": "", "config": "OspfArea::RANGE::cost" }
    ])";

    cli::tree::CommandTree t(flattenCommands(grammar));

    const cli::tree::Command ec = commandNamed(t, "stub");
    const cli::tree::CommandNode& en = ec.node();
    EXPECT_TRUE(en.hasEnumChange());
    EXPECT_EQ(en.regExt, static_cast<uint8_t>(config::OspfAreaType::STUB));

    const cli::tree::Command tc = commandNamed(t, "cost");
    const cli::tree::CommandNode& tup = tc.node();
    EXPECT_TRUE(tup.hasTuple());
    EXPECT_EQ(tup.regExt, 2u);
    EXPECT_EQ(tup.enumIndex(), static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>));
}

// THE LOOKUP TABLES "Registry::field::member" RESOLVES THROUGH

TEST_F(Internal_CliTreeTest, RuntimeTupleLookupMatchesTheTypedOne)
{
    constexpr uint16_t reg = config::registryIdV<config::OspfAreaRegistry>;
    constexpr uint16_t fld = static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>);

    static_assert(config::findTupleMemberAt(config::RegistryEntries{}, reg, fld,
                      utils::tokenHash("cost")) == 2);
    static_assert(config::findTupleMemberAt(config::RegistryEntries{}, reg, fld,
                      utils::tokenHash("nope")) == schema::TUPLE_NOT_FOUND);
    SUCCEED();
}

TEST_F(Internal_CliTreeTest, RuntimeEnumLookupChecksTheFieldsType)
{
    constexpr uint16_t reg = config::registryIdV<config::OspfAreaRegistry>;
    constexpr uint16_t fld = static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::AREA_TYPE>);

    constexpr config::EnumResolution good = config::resolveEnumAt(
        config::RegistryEntries{}, reg, fld, schema::TUPLE_NOT_FOUND,
        utils::tokenHash("OspfAreaType"), utils::tokenHash("STUB"));

    static_assert(good.fieldIsEnum);
    static_assert(good.typeMatched);
    static_assert(good.index == static_cast<uint16_t>(config::OspfAreaType::STUB));

    constexpr config::EnumResolution wrongType = config::resolveEnumAt(
        config::RegistryEntries{}, reg, fld, schema::TUPLE_NOT_FOUND,
        utils::tokenHash("Duplex"), utils::tokenHash("STUB"));

    static_assert(wrongType.fieldIsEnum);
    static_assert(!wrongType.typeMatched);
    static_assert(wrongType.index == schema::ENUM_NOT_FOUND);

    SUCCEED();
}

TEST_F(Internal_CliTreeTest, NonEnumFieldReportsItselfAsSuch)
{
    constexpr uint16_t reg = config::registryIdV<config::OspfAreaRegistry>;
    constexpr uint16_t fld = static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>);

    constexpr config::EnumResolution res = config::resolveEnumAt(
        config::RegistryEntries{}, reg, fld, schema::TUPLE_NOT_FOUND,
        utils::tokenHash("AreaType"), utils::tokenHash("STUB"));

    static_assert(!res.fieldIsEnum);
    SUCCEED();
}

// VARIABLE ARGUMENTS

TEST_F(Internal_CliTreeTest, ArgumentReachesTheVariablesLeaf)
{
    cli::tree::CommandTree t = buildWithVariables(
        R"([
            { "name": "area", "description": "", "subcommands": [
                { "name": "<kinds>", "description": "",
                  "args": { "config": "OspfArea::AREA_TYPE" } }
            ] }
        ])",
        R"({ "kinds": [ { "name": "stub", "description": "",
                          "config": "$config" } ] })");

    const cli::tree::Command leaf = commandAt(t, 0).at(0);

    EXPECT_EQ(leaf.name(), "stub");
    ASSERT_TRUE(leaf.node().hasConfig());
    EXPECT_EQ(leaf.node().fieldRegistryId(), ospfAreaRegistryId());
    EXPECT_EQ(leaf.node().enumIndex(),
              static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::AREA_TYPE>));
}

TEST_F(Internal_CliTreeTest, EveryExpandedSiblingGetsTheArgument)
{
    cli::tree::CommandTree t = buildWithVariables(
        R"([
            { "name": "area", "description": "", "subcommands": [
                { "name": "<kinds>", "description": "",
                  "args": { "config": "OspfArea::AREA_TYPE" } }
            ] }
        ])",
        R"({ "kinds": [
            { "name": "stub",   "description": "", "config": "$config" },
            { "name": "nssa",   "description": "", "config": "$config" },
            { "name": "normal", "description": "", "config": "$config" } ] })");

    const cli::tree::Command area = commandAt(t, 0);
    ASSERT_EQ(area.size(), 3u);

    for (size_t i = 0; i < area.size(); ++i)
        EXPECT_EQ(area.at(i).node().enumIndex(),
                  static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::AREA_TYPE>))
            << "sibling " << i;
}

TEST_F(Internal_CliTreeTest, UnpassedArgumentLeavesTheNodeUnbound)
{
    cli::tree::CommandTree t = buildWithVariables(
        R"([
            { "name": "area", "description": "", "subcommands": [
                { "name": "<kinds>", "description": "" }
            ] }
        ])",
        R"({ "kinds": [ { "name": "stub", "description": "",
                          "config": "$config" } ] })");

    EXPECT_FALSE(commandAt(t, 0).at(0).node().hasConfig());
}

TEST_F(Internal_CliTreeTest, ArgumentsForwardThroughNestedVariables)
{
    cli::tree::CommandTree t = buildWithVariables(
        R"([
            { "name": "area", "description": "", "subcommands": [
                { "name": "<outer>", "description": "",
                  "args": { "config": "OspfArea::AREA_TYPE" } }
            ] }
        ])",
        R"({
            "outer": [ { "name": "<inner>", "description": "",
                         "args": { "config": "$config" } } ],
            "inner": [ { "name": "stub", "description": "",
                         "config": "$config" } ]
        })");

    const cli::tree::Command leaf = commandAt(t, 0).at(0);

    EXPECT_EQ(leaf.name(), "stub");
    ASSERT_TRUE(leaf.node().hasConfig());
    EXPECT_EQ(leaf.node().enumIndex(),
              static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::AREA_TYPE>));
}

TEST_F(Internal_CliTreeTest, ArgumentCarriesAModeAndEnumToo)
{
    cli::tree::CommandTree t = buildWithVariables(
        R"([
            { "name": "area", "description": "", "subcommands": [
                { "name": "<kinds>", "description": "",
                  "args": { "config": "OspfArea::AREA_TYPE",
                            "kind": "OspfAreaType::STUB" } }
            ] }
        ])",
        R"({ "kinds": [ { "name": "stub", "description": "",
                          "config": "$config", "enum": "$kind" } ] })");

    const cli::tree::CommandNode& n = commandAt(t, 0).at(0).node();

    ASSERT_TRUE(n.hasEnumChange());
    EXPECT_EQ(n.regExt, static_cast<uint8_t>(config::OspfAreaType::STUB));
}

TEST_F(Internal_CliTreeTest, NonObjectArgsIsRejected)
{
    EXPECT_THROW(buildWithVariables(
        R"([ { "name": "<kinds>", "description": "", "args": "nope" } ])",
        R"({ "kinds": [ { "name": "stub", "description": "" } ] })"),
        std::runtime_error);
}

TEST_F(Internal_CliTreeTest, NonStringArgumentValueIsRejected)
{
    EXPECT_THROW(buildWithVariables(
        R"([ { "name": "<kinds>", "description": "", "args": { "config": 7 } } ])",
        R"({ "kinds": [ { "name": "stub", "description": "" } ] })"),
        std::runtime_error);
}

TEST_F(Internal_CliTreeTest, DuplicateArgumentNameIsRejected)
{
    EXPECT_THROW(buildWithVariables(
        R"([ { "name": "<kinds>", "description": "",
               "args": { "config": "OspfArea::AREA_TYPE",
                         "config": "OspfArea::AREA_TYPE" } } ])",
        R"({ "kinds": [ { "name": "stub", "description": "" } ] })"),
        std::runtime_error);
}

// MODE EXIT

TEST_F(Internal_CliTreeTest, ExitAndEndAreModeExitsByName)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "exit", "description": "" },
        { "name": "end",  "description": "" }
    ])");

    EXPECT_TRUE(commandAt(t, 0).node().hasModeExit());
    EXPECT_TRUE(commandAt(t, 1).node().hasModeExit());
}

TEST_F(Internal_CliTreeTest, AnOrdinaryCommandIsNotAModeExit)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "exited", "description": "" }
    ])");

    EXPECT_FALSE(commandAt(t, 0).node().hasModeExit());
}

TEST_F(Internal_CliTreeTest, ModeExitNeedsNoBoundField)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "exit", "description": "", "properties": ["mode_exit"] }
    ])");

    const cli::tree::CommandNode& n = commandAt(t, 0).node();

    EXPECT_TRUE(n.hasModeExit());
    EXPECT_FALSE(n.hasConfig());
    EXPECT_EQ(n.regExt, cli::tree::CommandNode::REGISTRY_EXT_NONE);
}

TEST_F(Internal_CliTreeTest, ExitingAndEnteringAModeIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "properties": ["mode_exit"],
          "config": "OspfArea::AREA_TYPE", "mode": "(config-router)#" }
    ])"), std::runtime_error);
}

// ENUM BITMAP FIELDS

TEST_F(Internal_CliTreeTest, EnumOnABitMapFieldResolvesTheMember)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "connected", "description": "",
          "config": "Eigrp::STUB", "enum": "EigrpStub::CONNECTED" }
    ])");

    const cli::tree::CommandNode& n = commandAt(t, 0).node();

    ASSERT_TRUE(n.hasEnumChange());
    EXPECT_TRUE(n.hasEnumBitMap());
    EXPECT_EQ(n.regExt, static_cast<uint8_t>(config::EigrpStub::CONNECTED));
}

TEST_F(Internal_CliTreeTest, EnumOnAValueFieldIsNotMarkedAsABitMap)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "stub", "description": "",
          "config": "OspfArea::AREA_TYPE", "enum": "OspfAreaType::STUB" }
    ])");

    const cli::tree::CommandNode& n = commandAt(t, 0).node();

    ASSERT_TRUE(n.hasEnumChange());
    EXPECT_FALSE(n.hasEnumBitMap());
}

TEST_F(Internal_CliTreeTest, BitMapMembersShareOneFieldWithoutColliding)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "connected", "description": "",
          "config": "Eigrp::STUB", "enum": "EigrpStub::CONNECTED" },
        { "name": "summary", "description": "",
          "config": "Eigrp::STUB", "enum": "EigrpStub::SUMMARY" },
        { "name": "static", "description": "",
          "config": "Eigrp::STUB", "enum": "EigrpStub::STATIC" }
    ])");

    EXPECT_EQ(commandNamed(t, "connected").node().regExt,
              static_cast<uint8_t>(config::EigrpStub::CONNECTED));
    EXPECT_EQ(commandNamed(t, "summary").node().regExt,
              static_cast<uint8_t>(config::EigrpStub::SUMMARY));
    EXPECT_EQ(commandNamed(t, "static").node().regExt,
              static_cast<uint8_t>(config::EigrpStub::STATIC));
}

TEST_F(Internal_CliTreeTest, BitMapEnumNamingAnAbsentMemberIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Eigrp::STUB", "enum": "EigrpStub::NO_SUCH_FLAG" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, BitMapEnumNamingTheWrongTypeIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Eigrp::STUB", "enum": "OspfAreaType::STUB" }
    ])"), std::runtime_error);
}

// MID-COMMAND REGISTRY CHANGE

TEST_F(Internal_CliTreeTest, BindingAContainerRescopesExplicitly)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "area", "description": "", "traverse": "Ospf::AREA_CONFIGS" }
    ])");

    const cli::tree::CommandNode& n = commandAt(t, 0).node();

    EXPECT_TRUE(n.hasTraverse());
    EXPECT_FALSE(n.hasConfig());
    EXPECT_EQ(n.enumIndex(), static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfRegistry, &config::OspfRegistry::AREA_CONFIGS>));

    // A rescope names no mode, so unlike a mode change it leaves regExt free.
    EXPECT_EQ(n.regExt, cli::tree::CommandNode::REGISTRY_EXT_NONE);
    EXPECT_FALSE(n.hasModeChange());
}

TEST_F(Internal_CliTreeTest, BindingAValueFieldDoesNotRescope)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "", "config": "Ospf::REFERENCE_BANDWIDTH" }
    ])");

    EXPECT_FALSE(commandAt(t, 0).node().hasTraverse());
}

TEST_F(Internal_CliTreeTest, AModeChangeOnAContainerIsNotARescope)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "", "config": "Ospf::AREA_CONFIGS",
          "mode": "(config-std-nacl)#" }
    ])");

    const cli::tree::CommandNode& n = commandAt(t, 0).node();
    EXPECT_TRUE(n.hasModeChange());
    EXPECT_FALSE(n.hasTraverse());
}

TEST_F(Internal_CliTreeTest, AContainerThatAlsoSetsAnEnumIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "traverse": "Ospf::AREA_CONFIGS",
          "enum": "OspfAreaType::STUB" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, ADescendantOfTheRescopedRegistryIsAccepted)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "area", "description": "", "traverse": "Ospf::AREA_CONFIGS",
          "subcommands": [
            { "name": "stub", "description": "", "config": "OspfArea::AREA_TYPE",
              "enum": "OspfAreaType::STUB" }
          ] }
    ])");

    const cli::tree::Command area = commandAt(t, 0);
    EXPECT_TRUE(area.node().hasTraverse());

    ASSERT_EQ(area.size(), 1u);
    EXPECT_EQ(area.at(0).node().fieldRegistryId(),
              config::registryIdV<config::OspfAreaRegistry>);
}

TEST_F(Internal_CliTreeTest, ADescendantOfAnotherRegistryIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "area", "description": "", "traverse": "Ospf::AREA_CONFIGS",
          "subcommands": [
            { "name": "priority", "description": "", "config": "Ospf::REFERENCE_BANDWIDTH" }
          ] }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, ADescendantWithNoConfigIsAccepted)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "area", "description": "", "traverse": "Ospf::AREA_CONFIGS",
          "subcommands": [
            { "name": "filler", "description": "" }
          ] }
    ])");

    EXPECT_TRUE(commandAt(t, 0).node().hasTraverse());
}

TEST_F(Internal_CliTreeTest, ANestedRescopeRebasesTheExpectation)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "address-family", "description": "",
          "traverse": "Bgp::AF_VRF",
          "subcommands": [
            { "name": "ipv4", "description": "",
              "traverse": "BgpAfVrf::IPV4_UNICAST",
              "subcommands": [
                { "name": "x", "description": "",
                  "config": "BgpAddressFamily::BGP_AGGREGATE_TIMER" }
              ] }
          ] }
    ])");

    const cli::tree::Command af = commandAt(t, 0);
    ASSERT_EQ(af.size(), 1u);
    EXPECT_TRUE(af.node().hasTraverse());

    const cli::tree::Command base = af.at(0);
    ASSERT_EQ(base.size(), 1u);
    EXPECT_TRUE(base.node().hasTraverse());

    EXPECT_EQ(base.at(0).node().fieldRegistryId(),
              config::registryIdV<config::BgpAddressFamilyRegistry>);
}

TEST_F(Internal_CliTreeTest, ANestedRescopeOfAForeignRegistryIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "area", "description": "", "traverse": "Ospf::AREA_CONFIGS",
          "subcommands": [
            { "name": "again", "description": "", "traverse": "Ospf::AREA_CONFIGS" }
          ] }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, NewFlagsSurviveSerialization)
{
    cli::tree::CommandTree t(flattenCommands(R"([
        { "name": "connected", "description": "",
          "config": "Eigrp::STUB", "enum": "EigrpStub::CONNECTED" },
        { "name": "area", "description": "", "traverse": "Ospf::AREA_CONFIGS" }
    ])"));

    const cli::tree::CommandNode& flag = commandNamed(t, "connected").node();
    EXPECT_TRUE(flag.hasEnumBitMap());
    EXPECT_EQ(flag.regExt, static_cast<uint8_t>(config::EigrpStub::CONNECTED));

    EXPECT_TRUE(commandNamed(t, "area").node().hasTraverse());
}

// DEFERRED VALUES AND RESOLVERS

TEST_F(Internal_CliTreeTest, DeferredKeepsItsFieldAndCarriesTheKey)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "cost", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "auto_cost" },
        { "name": "compute", "description": "", "resolver": "auto_cost" }
    ])");

    const cli::tree::CommandNode& d = commandNamed(t, "cost").node();

    ASSERT_TRUE(d.hasDeferred());
    EXPECT_FALSE(d.hasResolver());
    ASSERT_TRUE(d.hasConfig());
    EXPECT_EQ(d.enumIndex(), static_cast<uint16_t>(config::refl::fieldIndexV<config::OspfRegistry, &config::OspfRegistry::REFERENCE_BANDWIDTH>));
}

TEST_F(Internal_CliTreeTest, OneKeyNumbersTheSameOnBothSides)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "cost", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "auto_cost" },
        { "name": "compute", "description": "", "resolver": "auto_cost" }
    ])");

    const cli::tree::CommandNode& d = commandNamed(t, "cost").node();
    const cli::tree::CommandNode& r = commandNamed(t, "compute").node();

    ASSERT_TRUE(d.hasDeferred());
    ASSERT_TRUE(r.hasResolver());
    EXPECT_EQ(d.deferKey(), r.deferKey());
    EXPECT_EQ(d.deferKey(), 0u);
}

TEST_F(Internal_CliTreeTest, DistinctKeysGetDistinctIds)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "a", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "key_a" },
        { "name": "ra", "description": "", "resolver": "key_a" },
        { "name": "b", "description": "",
          "config": "Ospf::SHUTDOWN", "deferred": "key_b" },
        { "name": "rb", "description": "", "resolver": "key_b" }
    ])");

    EXPECT_EQ(commandNamed(t, "a").node().deferKey(), 0u);
    EXPECT_EQ(commandNamed(t, "ra").node().deferKey(), 0u);
    EXPECT_EQ(commandNamed(t, "b").node().deferKey(), 1u);
    EXPECT_EQ(commandNamed(t, "rb").node().deferKey(), 1u);
}

TEST_F(Internal_CliTreeTest, SeveralDeferredCommandsMayShareOneField)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "a", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "key_a" },
        { "name": "b", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "key_b" },
        { "name": "ra", "description": "", "resolver": "key_a" },
        { "name": "rb", "description": "", "resolver": "key_b" }
    ])");

    EXPECT_NE(commandAt(t, 0).node().deferKey(), commandAt(t, 1).node().deferKey());
}

TEST_F(Internal_CliTreeTest, DeferredWithoutAFieldIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "deferred": "k" },
        { "name": "r", "description": "", "resolver": "k" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, ADeferredKeyNothingResolvesIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "auto_cost" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, AResolverNothingDefersUnderIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "r", "description": "", "resolver": "orphan" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, AMisspelledKeyPairsWithNothing)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "auto_cost" },
        { "name": "r", "description": "", "resolver": "auto_cst" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, DeferredAndResolverOnOneCommandIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "", "config": "Ospf::REFERENCE_BANDWIDTH",
          "deferred": "a", "resolver": "b" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, DeferredAlongsideAnEnumMemberIsAccepted)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "", "config": "OspfArea::AREA_TYPE",
          "enum": "OspfAreaType::STUB", "deferred": "k" },
        { "name": "r", "description": "", "resolver": "k" }
    ])");

    const cli::tree::CommandNode& d = commandNamed(t, "x").node();

    EXPECT_TRUE(d.hasDeferred());
    EXPECT_TRUE(d.hasEnumChange());
}

TEST_F(Internal_CliTreeTest, DeferredAlongsideAModeChangeIsAccepted)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "", "config": "Ospf::AREA_CONFIGS",
          "mode": "(config-router)#/ospf", "deferred": "k" },
        { "name": "r", "description": "", "resolver": "k" }
    ])");

    const cli::tree::CommandNode& d = commandNamed(t, "x").node();

    EXPECT_TRUE(d.hasDeferred());
    EXPECT_TRUE(d.hasModeChange());
}

TEST_F(Internal_CliTreeTest, DeferredOnAContainerIsAccepted)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "",
          "traverse": "Ospf::AREA_CONFIGS", "deferred": "k" },
        { "name": "r", "description": "", "resolver": "k" }
    ])");

    const cli::tree::CommandNode& d = commandNamed(t, "x").node();

    ASSERT_TRUE(d.hasDeferred());
    EXPECT_FALSE(d.hasTraverse());
}

TEST_F(Internal_CliTreeTest, ADeferredContainerDoesNotRescopeInPlace)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "",
          "traverse": "Ospf::AREA_CONFIGS", "deferred": "k" },
        { "name": "r", "description": "", "resolver": "k" }
    ])");

    EXPECT_FALSE(commandAt(t, 0).node().hasTraverse());
}

TEST_F(Internal_CliTreeTest, AnUndeferredContainerStillRescopes)
{
    cli::tree::CommandTree t = buildCommands(R"([
        { "name": "x", "description": "", "traverse": "Ospf::AREA_CONFIGS" }
    ])");

    EXPECT_TRUE(commandAt(t, 0).node().hasTraverse());
}

TEST_F(Internal_CliTreeTest, AResolverOnAContainerIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "k" },
        { "name": "r", "description": "",
          "traverse": "Ospf::AREA_CONFIGS", "resolver": "k" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, AnEmptyDeferralKeyIsRejected)
{
    EXPECT_THROW(buildCommands(R"([
        { "name": "x", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "" }
    ])"), std::runtime_error);
}

TEST_F(Internal_CliTreeTest, DeferralSurvivesSerialization)
{
    cli::tree::CommandTree t(flattenCommands(R"([
        { "name": "cost", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "auto_cost" },
        { "name": "compute", "description": "", "resolver": "auto_cost" }
    ])"));

    const cli::tree::CommandNode& d = commandNamed(t, "cost").node();
    const cli::tree::CommandNode& r = commandNamed(t, "compute").node();

    EXPECT_TRUE(d.hasDeferred());
    EXPECT_TRUE(r.hasResolver());
    EXPECT_EQ(d.deferKey(), r.deferKey());
    EXPECT_TRUE(d.hasConfig());
}

// REPEAT SET SCOPES

// A set under a traversal, with one member that traverses deeper and one that writes the set's own registry.
constexpr const char* REPEAT_SCOPE_GRAMMAR = R"([
    { "name": "area", "description": "",
      "subcommands": [
        { "name": "<0-4294967295>", "description": "",
          "traverse": "Ospf::AREA_CONFIGS", "properties": [ "recursive" ],
          "subcommands": [
            { "name": "<cr>", "description": "" },
            { "name": "default-cost", "description": "",
              "subcommands": [
                { "name": "<0-16777214>", "description": "", "config": "OspfArea::DEFAULT_COST",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] },
            { "name": "virtual-link", "description": "",
              "subcommands": [
                { "name": "<1-4294967295>", "description": "", "traverse": "OspfArea::VIRTUAL_LINKS",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
          ] }
      ] }
])";

TEST_F(Internal_CliTreeTest, ARepeatedMemberStartsInTheSetScopeAfterASiblingTraversed)
{
    OspfFixture f(REPEAT_SCOPE_GRAMMAR);

    cli::tree::Command area   = f.cmd(0);
    cli::tree::Command number = area.at(0);
    cli::tree::Command link   = childNamed(number, "virtual-link");
    cli::tree::Command cost   = childNamed(number, "default-cost");

    Line line;
    line.push("area", area);
    line.push("5", number);
    line.push("virtual-link", link);
    line.push("7", link.at(0));
    line.push("default-cost", cost);
    line.push("9", cost.at(0));

    EXPECT_TRUE(f.exec.execute(line.tokens()));
    ASSERT_EQ(areaCount(f.reg), 1u);
    EXPECT_TRUE(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::VIRTUAL_LINKS>().contains(7u));
    ASSERT_TRUE(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::DEFAULT_COST>().hasValue());
    EXPECT_EQ(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::DEFAULT_COST>().load(), 9u);
}

TEST_F(Internal_CliTreeTest, ARepeatedMemberMayTraverseAfterASiblingWrote)
{
    OspfFixture f(REPEAT_SCOPE_GRAMMAR);

    cli::tree::Command area   = f.cmd(0);
    cli::tree::Command number = area.at(0);
    cli::tree::Command link   = childNamed(number, "virtual-link");
    cli::tree::Command cost   = childNamed(number, "default-cost");

    Line line;
    line.push("area", area);
    line.push("5", number);
    line.push("default-cost", cost);
    line.push("9", cost.at(0));
    line.push("virtual-link", link);
    line.push("7", link.at(0));

    EXPECT_TRUE(f.exec.execute(line.tokens()));
    ASSERT_EQ(areaCount(f.reg), 1u);
    EXPECT_TRUE(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::VIRTUAL_LINKS>().contains(7u));
    EXPECT_TRUE(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::DEFAULT_COST>().hasValue());
}

// DEFERRED EXECUTION

TEST_F(Internal_CliTreeTest, ABareDeferredLineIndexesAtTheCr)
{
    OspfFixture f(AREA_GRAMMAR);

    cli::tree::Command area       = f.cmd(0);
    cli::tree::Command number     = area.at(0);
    cli::tree::Command filterList = number.at(0);
    cli::tree::Command prefix     = filterList.at(0);
    cli::tree::Command word       = prefix.at(0);
    cli::tree::Command in         = word.at(0);
    cli::tree::Command cr         = in.at(0);

    Line line;
    line.push("area", area);
    line.push("5", number);
    line.push("filter-list", filterList);
    line.push("prefix", prefix);
    line.push("WORDVAL", word);
    line.push("in", in);
    line.pushCr(cr);

    EXPECT_TRUE(f.exec.execute(line.tokens()));
    ASSERT_EQ(areaCount(f.reg), 1u);
    EXPECT_EQ(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::FILTER_LIST_IN>().load(), "WORDVAL");
}

TEST_F(Internal_CliTreeTest, WithoutTheResolverNothingIsIndexed)
{
    OspfFixture f(AREA_GRAMMAR);

    cli::tree::Command area       = f.cmd(0);
    cli::tree::Command number     = area.at(0);
    cli::tree::Command filterList = number.at(0);
    cli::tree::Command prefix     = filterList.at(0);
    cli::tree::Command word       = prefix.at(0);

    Line line;
    line.push("area", area);
    line.push("5", number);
    line.push("filter-list", filterList);
    line.push("prefix", prefix);
    line.push("WORDVAL", word);

    f.exec.execute(line.tokens());

    ASSERT_EQ(areaCount(f.reg), 1u);
    EXPECT_FALSE(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::FILTER_LIST_IN>().overridden());
    EXPECT_FALSE(areaAt(f.reg, 5).get<&config::OspfAreaRegistry::FILTER_LIST_OUT>().overridden());
}

TEST_F(Internal_CliTreeTest, AValueRunDoesNotSwallowTheResolverBehindIt)
{
    OspfFixture f(AREA_GRAMMAR);

    cli::tree::Command area       = f.cmd(0);
    cli::tree::Command number     = area.at(0);
    cli::tree::Command filterList = number.at(0);
    cli::tree::Command prefix     = filterList.at(0);
    cli::tree::Command word       = prefix.at(0);
    cli::tree::Command out        = word.at(1);
    cli::tree::Command cr         = out.at(0);

    Line line;
    line.push("area", area);
    line.push("7", number);
    line.push("filter-list", filterList);
    line.push("prefix", prefix);
    line.push("WORDVAL", word);
    line.push("out", out);
    line.pushCr(cr);

    EXPECT_TRUE(f.exec.execute(line.tokens()));

    // The value landed where it was typed...
    ASSERT_EQ(areaCount(f.reg), 1u);
    EXPECT_EQ(areaAt(f.reg, 7).get<&config::OspfAreaRegistry::FILTER_LIST_OUT>().load(), "WORDVAL");

    EXPECT_EQ(areaCount(f.reg), 1u);
}

TEST_F(Internal_CliTreeTest, TheRescopeDoesNotOutliveTheLine)
{
    OspfFixture f(AREA_GRAMMAR);

    cli::tree::Command area   = f.cmd(0);
    cli::tree::Command number = area.at(0);
    cli::tree::Command cr     = number.at(1);

    void* entry = f.ctx.ctx;

    Line first;
    first.push("area", area);
    first.push("1", number);
    first.pushCr(cr);
    ASSERT_TRUE(f.exec.execute(first.tokens()));

    EXPECT_EQ(f.ctx.ctx, entry);

    Line second;
    second.push("area", area);
    second.push("2", number);
    second.pushCr(cr);
    ASSERT_TRUE(f.exec.execute(second.tokens()));

    EXPECT_EQ(areaCount(f.reg), 2u);
}

TEST_F(Internal_CliTreeTest, AKeyThatWillNotTranslateIndexesNothing)
{
    OspfFixture f(AREA_GRAMMAR);

    cli::tree::Command area   = f.cmd(0);
    cli::tree::Command number = area.at(0);

    Line line;
    line.push("area", area);
    line.push("not-a-number", number);
    line.pushCr(number.at(1));

    EXPECT_FALSE(f.exec.execute(line.tokens()));
    EXPECT_EQ(areaCount(f.reg), 0u);
    EXPECT_EQ(f.ctx.ctx, static_cast<void*>(&f.reg));
}

TEST_F(Internal_CliTreeTest, AFieldThatIsNotAnOwnedListRefusesQuietly)
{
    OspfFixture f(R"([
        { "name": "cost", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "cost",
          "subcommands": [
            { "name": "<cr>", "description": "", "resolver": "cost" }
          ] }
    ])");

    cli::tree::Command cost = f.cmd(0);

    Line line;
    line.push("100", cost);
    line.pushCr(cost.at(0));

    EXPECT_FALSE(f.exec.execute(line.tokens()));
    EXPECT_EQ(f.ctx.ctx, static_cast<void*>(&f.reg));
}

// DEFERRED/RESOLVER MERGE

TEST_F(Internal_CliTreeTest, AResolverNamingADifferentFieldRunsAlongsideTheDeferredWrite)
{
    OspfFixture f(R"([
        { "name": "cost", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "k",
          "subcommands": [
            { "name": "disable", "description": "",
              "config": "Ospf::SHUTDOWN", "resolver": "k" }
          ] }
    ])");

    cli::tree::Command cost    = f.cmd(0);
    cli::tree::Command disable = cost.at(0);

    Line line;
    line.push("100", cost);
    line.push("disable", disable);

    EXPECT_TRUE(f.exec.execute(line.tokens()));

    EXPECT_EQ(f.reg.get<&config::OspfRegistry::REFERENCE_BANDWIDTH>().load(), 100u);
    EXPECT_TRUE(f.reg.get<&config::OspfRegistry::SHUTDOWN>().load());
}

TEST_F(Internal_CliTreeTest, AResolverNamingTheSameFieldAgreesRatherThanConflicts)
{
    OspfFixture f(R"([
        { "name": "cost", "description": "",
          "config": "Ospf::REFERENCE_BANDWIDTH", "deferred": "k",
          "subcommands": [
            { "name": "<cr>", "description": "",
              "config": "Ospf::REFERENCE_BANDWIDTH", "resolver": "k" }
          ] }
    ])");

    cli::tree::Command cost = f.cmd(0);

    Line line;
    line.push("250", cost);
    line.pushCr(cost.at(0));

    EXPECT_TRUE(f.exec.execute(line.tokens()));
    EXPECT_EQ(f.reg.get<&config::OspfRegistry::REFERENCE_BANDWIDTH>().load(), 250u);
}

// SHARED SUBTREES

namespace
{
std::string twinBranches(bool identical)
{
    return std::string(R"({
    "(config)#": [
        { "name": "show", "description": "", "subcommands": [
            { "name": "ip", "description": "", "subcommands": [
                { "name": "brief", "description": "" },
                { "name": "detail", "description": "" }
            ]},
            { "name": "ipv6", "description": "", "subcommands": [
                { "name": "brief", "description": "" },
                { "name": ")") + (identical ? "detail" : "verbose") + R"(", "description": "" }
            ]}
        ]}
    ]
})";
}

// Visits every node below c, root first, handing each its expected ancestor names nearest first.
void forEachWithLineage(const cli::tree::Command& c, std::vector<std::string>& lineage,
                        const std::function<void(const cli::tree::Command&, const std::vector<std::string>&)>& visit)
{
    visit(c, lineage);
    lineage.insert(lineage.begin(), std::string(c.name()));
    for (cli::tree::Command child : c)
        forEachWithLineage(child, lineage, visit);
    lineage.erase(lineage.begin());
}
}

TEST_F(Internal_CliTreeTest, IdenticalSubtreesShrinkTheBinary)
{
    EXPECT_LT(flattenLiteral(twinBranches(true)).size(), flattenLiteral(twinBranches(false)).size());
}

TEST_F(Internal_CliTreeTest, SharedNodesKeepDistinctIndices)
{
    cli::tree::CommandTree t = build(twinBranches(true));
    const cli::tree::Command show = t.modeEntry(0).commands().at(0);
    const cli::tree::Command ip = show.at(show.find("ip"));
    const cli::tree::Command ipv6 = show.at(show.find("ipv6"));

    EXPECT_NE(ip.at(0).nodeIndex(), ipv6.at(0).nodeIndex());
    EXPECT_NE(ip.at(1).nodeIndex(), ipv6.at(1).nodeIndex());
    EXPECT_EQ(ipv6.at(ipv6.find("detail")).name(), "detail");
}

TEST_F(Internal_CliTreeTest, SharedNodesRecoverTheirOwnAncestors)
{
    cli::tree::CommandTree t = build(twinBranches(true));
    const cli::tree::Command show = t.modeEntry(0).commands().at(0);
    const cli::tree::Command ip = show.at(show.find("ip"));
    const cli::tree::Command ipv6 = show.at(show.find("ipv6"));

    const std::vector<cli::tree::Command> viaIp = ip.at(0).path();
    const std::vector<cli::tree::Command> viaIpv6 = ipv6.at(0).path();

    ASSERT_EQ(viaIp.size(), 4u);
    ASSERT_EQ(viaIpv6.size(), 4u);
    EXPECT_EQ(viaIp[0].name(), "brief");
    EXPECT_EQ(viaIp[1].name(), "ip");
    EXPECT_EQ(viaIpv6[1].name(), "ipv6");
    EXPECT_EQ(viaIp[2].name(), "show");
    EXPECT_EQ(viaIp[1].nodeIndex(), ip.nodeIndex());
    EXPECT_EQ(viaIpv6[1].nodeIndex(), ipv6.nodeIndex());
    EXPECT_EQ(ip.at(0).ancestors().size(), 3u);
    EXPECT_EQ(ip.at(0).depth(), 4u);
    EXPECT_TRUE(t.modeEntry(0).commands().ancestors().empty());
}

TEST_F(Internal_CliTreeTest, ContainsIsPathAncestry)
{
    cli::tree::CommandTree t = build(twinBranches(true));
    const cli::tree::Command show = t.modeEntry(0).commands().at(0);
    const cli::tree::Command ip = show.at(show.find("ip"));
    const cli::tree::Command ipv6 = show.at(show.find("ipv6"));

    EXPECT_TRUE(show.contains(ip.at(1)));
    EXPECT_TRUE(ip.contains(ip.at(1)));
    EXPECT_TRUE(ip.contains(ip));
    EXPECT_FALSE(ip.contains(ipv6.at(1)));
    EXPECT_FALSE(ip.at(1).contains(ip));
}

TEST_F(Internal_CliTreeTest, EveryIndexRebindsToItsOwnPath)
{
    cli::tree::CommandTree t = build(twinBranches(true));

    size_t seen = 0;
    for (size_t m = 0; m < t.modeCount(); ++m)
    {
        std::vector<std::string> lineage;
        forEachWithLineage(t.modeEntry(m).commands(), lineage,
            [&](const cli::tree::Command& c, const std::vector<std::string>& expected)
            {
                ++seen;
                const cli::tree::Command again = cli::tree::Command::rebind(&t, c.nodeIndex());
                ASSERT_TRUE(again.valid());
                EXPECT_EQ(again.nodeIndex(), c.nodeIndex());
                EXPECT_EQ(again.name(), c.name());

                const std::vector<cli::tree::Command> up = c.ancestors();
                ASSERT_EQ(up.size(), expected.size());
                for (size_t i = 0; i < up.size(); ++i)
                    EXPECT_EQ(std::string(up[i].name()), expected[i]);
            });
    }
    EXPECT_EQ(seen, 8u);
}

TEST_F(Internal_CliTreeTest, IndicesAreUniqueAndDense)
{
    cli::tree::CommandTree t = build(twinBranches(true));

    std::set<uint32_t> indices;
    std::function<void(const cli::tree::Command&)> walk = [&](const cli::tree::Command& c)
    {
        EXPECT_TRUE(indices.insert(c.nodeIndex()).second);
        for (cli::tree::Command child : c) walk(child);
    };
    for (size_t m = 0; m < t.modeCount(); ++m) walk(t.modeEntry(m).commands());

    ASSERT_FALSE(indices.empty());
    EXPECT_EQ(*indices.begin(), 0u);
    EXPECT_EQ(*indices.rbegin(), indices.size() - 1);
    EXPECT_FALSE(cli::tree::Command::rebind(&t, static_cast<uint32_t>(indices.size())).valid());
}

TEST_F(Internal_CliTreeTest, PortPlaceholdersAreNumberedPerTypeNotShared)
{
    cli::tree::CommandTree t = build(PORT_GRAMMAR);
    t.applyPortCounts({{"GigabitEthernet", 10}, {"FastEthernet", 4}});

    // Subtrees holding a placeholder are never shared, so each type keeps its own count.
    EXPECT_EQ(portNode(t, "GigabitEthernet").name(), "<0-9>");
    EXPECT_EQ(portNode(t, "FastEthernet").name(), "<0-3>");
}
