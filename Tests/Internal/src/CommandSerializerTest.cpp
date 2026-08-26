// Internal_CommandSerializerTest.cpp

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

#include <cli/tree/CommandTree.h>
#include <cli/tree/nodes/Command.h>
#include <registry/components/router/EigrpRegistry.h>
#include <registry/components/router/OspfRegistry.h>
#include <registry/serializer/CommandPath.hpp>
#include <registry/serializer/ConfigSerializer.hpp>
#include <registry/serializer/ConfigWriter.hpp>
#include <registry/serializer/ValueFormat.hpp>

using namespace cli;
using namespace cli::tree;
using namespace config::serializer;

namespace
{
// A grammar directory that deletes itself. Mirrors CliTreeTest.cpp's helper of
// the same shape -- flattenDir reads the grammar off disk, so a case that
// states its grammar inline needs it materialized somewhere first.
class TempGrammarDir
{
public:
    TempGrammarDir()
    {
        static std::atomic<unsigned> counter{0};
        dir = std::filesystem::temp_directory_path()
            / ("cmdserializer-test-" + std::to_string(::getpid())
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

// One mode, prompt fixed to "(config-router)#" -- every case here only cares
// about the command list, not mode navigation.
CommandTree buildCommands(const std::string& commandsArray)
{
    TempGrammarDir dir;
    dir.write("Mode0",
        "{\n  \"prompt\": \"(config-router)#\",\n"
        "  \"commands\": " + commandsArray + "\n}");
    return CommandTree(parser::flattenDir(dir.path()));
}

// Builds the tree and indexes it in one step, since every test needs both.
//
// CommandPathIndex keeps a pointer into the tree it was built from
// (CommandPath.hpp's sourceTree), captured once at construction. The tree
// therefore has to sit at a stable address before indexing starts and stay
// there afterward -- returning a CommandTree by value (even via a structured
// binding, which still move-constructs the bound object) would leave
// sourceTree pointing at a since-relocated CommandTree. Heap-allocating it
// sidesteps that: the CommandTree object itself never moves again once
// built, only the owning pointer returned alongside the index does.
std::pair<std::unique_ptr<CommandTree>, CommandPathIndex> buildIndexed(const std::string& commandsArray)
{
    auto tree = std::make_unique<CommandTree>(buildCommands(commandsArray));
    CommandPathIndex index(*tree);
    return {std::move(tree), std::move(index)};
}

/// @brief Wraps a pre-built CommandTree with its index, same lifetime contract as buildIndexed.
std::pair<std::unique_ptr<CommandTree>, CommandPathIndex> indexTree(CommandTree tree)
{
    auto owned = std::make_unique<CommandTree>(std::move(tree));
    CommandPathIndex index(*owned);
    return {std::move(owned), std::move(index)};
}

/// @brief Builds a tree from one or more complete mode-file JSON objects, for cases that need
/// to control a mode's "registry" key directly (buildCommands's fixed template omits it).
CommandTree buildModes(std::initializer_list<std::string> modeFiles)
{
    TempGrammarDir dir;
    size_t n = 0;
    for (const std::string& modeJson : modeFiles)
        dir.write("Mode" + std::to_string(n++), modeJson);
    return CommandTree(parser::flattenDir(dir.path()));
}
}

// ============================================================================
// ConfigWriter
// ============================================================================

TEST(Internal_ConfigWriterTest, SingleLineWrite)
{
    ConfigWriter writer;
    writer.line("router ospf 1");

    EXPECT_EQ(writer.str(), "router ospf 1\n");
}

TEST(Internal_ConfigWriterTest, MultipleLines)
{
    ConfigWriter writer;
    writer.line("router ospf 1");
    writer.line("area 0 range 10.0.0.0 255.255.255.0");

    EXPECT_EQ(writer.str(), "router ospf 1\narea 0 range 10.0.0.0 255.255.255.0\n");
}

TEST(Internal_ConfigWriterTest, IndentedScope)
{
    ConfigWriter writer;
    writer.line("router ospf 1");
    {
        ConfigWriter::Scope scope = writer.scope();
        writer.line("area 0 range 10.0.0.0 255.255.255.0");
    }
    writer.line("router bgp 65000");

    EXPECT_EQ(writer.str(),
        "router ospf 1\n area 0 range 10.0.0.0 255.255.255.0\nrouter bgp 65000\n");
}

TEST(Internal_ConfigWriterTest, NestedScopes)
{
    ConfigWriter writer;
    writer.line("router ospf 1");
    {
        ConfigWriter::Scope s1 = writer.scope();
        writer.line("area 1");
        {
            ConfigWriter::Scope s2 = writer.scope();
            writer.line("range 10.0.0.0 255.255.255.0");
        }
    }

    EXPECT_EQ(writer.str(), "router ospf 1\n area 1\n  range 10.0.0.0 255.255.255.0\n");
}

TEST(Internal_ConfigWriterTest, CustomIndentWidth)
{
    ConfigWriter writer(4);
    writer.line("router ospf 1");
    {
        ConfigWriter::Scope scope = writer.scope();
        writer.line("area 0");
    }

    EXPECT_EQ(writer.str(), "router ospf 1\n    area 0\n");
}

TEST(Internal_ConfigWriterTest, BlankLineInsertion)
{
    ConfigWriter writer;
    writer.line("router ospf 1");
    writer.blank();
    writer.line("router bgp 65000");

    EXPECT_EQ(writer.str(), "router ospf 1\n\nrouter bgp 65000\n");
}

TEST(Internal_ConfigWriterTest, VectorOfWordsJoin)
{
    ConfigWriter writer;
    writer.line(std::vector<std::string>{"ip", "address", "10.0.0.1"});

    EXPECT_EQ(writer.str(), "ip address 10.0.0.1\n");
}

TEST(Internal_ConfigWriterTest, ScopePopRestoresDepth)
{
    ConfigWriter writer;
    writer.line("level 0");
    {
        ConfigWriter::Scope s = writer.scope();
        writer.line("level 1");
    }
    writer.line("back to level 0");

    EXPECT_EQ(writer.str(), "level 0\n level 1\nback to level 0\n");
}

TEST(Internal_ConfigWriterTest, DepthBoundary)
{
    ConfigWriter writer;
    writer.pop();
    writer.pop();
    writer.line("depth should not go negative");

    EXPECT_EQ(writer.str(), "depth should not go negative\n");
}

TEST(Internal_ConfigWriterTest, Take)
{
    ConfigWriter writer;
    writer.line("test");

    std::string taken = writer.take();
    EXPECT_EQ(taken, "test\n");
    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigWriterTest, ZeroIndentWidth)
{
    ConfigWriter writer(0);
    writer.line("root");
    {
        ConfigWriter::Scope scope = writer.scope();
        writer.line("child");
    }

    EXPECT_EQ(writer.str(), "root\nchild\n");
}

TEST(Internal_ConfigWriterTest, DeepNestedScopes)
{
    // Scope is move-only RAII, so depth is driven with push()/pop() directly
    // rather than holding a vector of live scopes.
    ConfigWriter writer;

    for (int i = 0; i < 50; ++i)
    {
        writer.line("level " + std::to_string(i));
        writer.push();
    }
    writer.line("deepest");

    EXPECT_NE(writer.str().find("deepest"), std::string::npos);
    EXPECT_EQ(writer.str().find("level 0"), 0u);
}

// ============================================================================
// ValueFormat
// ============================================================================

TEST(Internal_ValueFormatTest, FormatIntegers)
{
    EXPECT_EQ(formatValue(uint32_t(42)), "42");
    EXPECT_EQ(formatValue(uint32_t(0)), "0");
    EXPECT_EQ(formatValue(int32_t(-42)), "-42");
    EXPECT_EQ(formatValue(uint8_t(255)), "255");
    EXPECT_EQ(formatValue(int8_t(-128)), "-128");
    EXPECT_EQ(formatValue(uint16_t(1234)), "1234");
}

TEST(Internal_ValueFormatTest, FormatString)
{
    EXPECT_EQ(formatValue(std::string("hello")), "hello");
    std::string_view sv = "test";
    EXPECT_EQ(formatValue(sv), "test");
}

TEST(Internal_ValueFormatTest, FormatIPv4Address)
{
    EXPECT_EQ(formatValue(types::IPv4Address(0xC0A80101)), "192.168.1.1");
    EXPECT_EQ(formatValue(types::IPv4Address(uint32_t{0})), "0.0.0.0");
    EXPECT_EQ(formatValue(types::IPv4Address(~uint32_t{0})), "255.255.255.255");
}

TEST(Internal_ValueFormatTest, FormatIPv4Prefix)
{
    EXPECT_EQ(formatValue(types::IPv4Prefix(0x0A000000, 8)), "10.0.0.0/8");
    EXPECT_EQ(formatValue(types::IPv4Prefix(0xC0A80101, 32)), "192.168.1.1/32");
}

TEST(Internal_ValueFormatTest, FormatBoolIsDeleted)
{
    // formatValue(bool) is a hard =delete rather than SFINAE'd away, so a
    // bool argument is a compile error at the call site -- checked here via
    // the serializer's own SerializableScalar concept, which is what
    // actually gates a bool field away from the generic "path + value" path.
    EXPECT_FALSE(SerializableScalar<bool>);
    EXPECT_TRUE(SerializableScalar<uint32_t>);
}

TEST(Internal_ValueFormatTest, FormatInterfaceKey)
{
    interface::InterfaceKey key(interface::InterfaceType::GIGABIT_ETHERNET, 0.0f);
    EXPECT_EQ(formatValue(key), "GigabitEthernet 0");
}

TEST(Internal_ValueFormatTest, FormatInterfaceKeySubInterface)
{
    // The sub-interface number is fixed-point at 1/256 (encodeInterfaceKey),
    // so only a multiple of 1/256 round-trips exactly through formatValue --
    // 0.5 (128/256) does; 0.1 does not (it prints as 0.097656).
    interface::InterfaceKey key(interface::InterfaceType::GIGABIT_ETHERNET, 0.5f);
    EXPECT_EQ(formatValue(key), "GigabitEthernet 0.5");
}

TEST(Internal_ValueFormatTest, FormatEnumMember)
{
    EXPECT_EQ(formatValue(config::OspfAreaType::STUB), "stub");
    EXPECT_EQ(formatValue(config::OspfAreaType::NORMAL), "normal");
}

// ============================================================================
// CommandPathIndex
// ============================================================================

TEST(Internal_CommandPathIndexTest, LookupUnknownFieldReturnsEmpty)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "hostname", "description": "", "config": "Ospf::HELLO_QUEUE_DEPTH::depth",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    CommandWords words = index.lookup(cli::tree::CommandNode::packConfig(9999, 0));
    EXPECT_TRUE(words.words.empty());
}

TEST(Internal_CommandPathIndexTest, LookupPlainField)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "",
          "config": "Ospf::ROUTER_ID",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    const uint16_t regId = config::registryIdV<config::Ospf>;
    const uint32_t configId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::Ospf::ROUTER_ID));

    CommandWords words = index.lookup(configId);
    ASSERT_EQ(words.words.size(), 1u);
    EXPECT_EQ(words.words[0], "router-id");
}

TEST(Internal_CommandPathIndexTest, FirstSeenWinsOnDuplicateBinding)
{
    // Two nodes bind the same bool field (a value form and its "no" form would
    // be the real-world shape); the walk keeps whichever it reaches first.
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "alias-nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    const uint16_t regId = config::registryIdV<config::OspfArea>;
    const uint32_t configId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::OspfArea::NSSA_DEFAULT_ORIGINATE));

    CommandWords words = index.lookup(configId);
    ASSERT_EQ(words.words.size(), 1u);
    EXPECT_EQ(words.words[0], "nssa-default-originate");
}

// ============================================================================
// ConfigSerializer -- scalar fields
// ============================================================================

TEST(Internal_ConfigSerializerTest, SkipsUnoverriddenFields)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, SerializesOverriddenScalar)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<config::Ospf::ROUTER_ID>().set(16843009u); // 1.1.1.1 packed as a plain uint32_t

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "router-id 16843009\n");
}

TEST(Internal_ConfigSerializerTest, BoolTrueOmitsNegation)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::NSSA_DEFAULT_ORIGINATE>().set(true);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "nssa-default-originate\n");
}

TEST(Internal_ConfigSerializerTest, BoolFalsePrependsNo)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::NSSA_DEFAULT_ORIGINATE>().set(false);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "no nssa-default-originate\n");
}

TEST(Internal_ConfigSerializerTest, MultipleBoolFieldsAllSerializeIndependently)
{
    // Regression: serializeScalar's "no formatValue overload -> skip" branch
    // used to run before the bool check, so formatValue(bool)'s deliberate
    // =delete made every bool field look unformattable and get silently
    // dropped -- not just the field under test, every bool field on the
    // registry. Exercises three at once so a fix that only special-cases the
    // one field under direct test would not be enough to pass this.
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "nssa-no-redistribution", "description": "", "config": "OspfArea::NSSA_NO_REDISTRIBUTION",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "no-summary", "description": "", "config": "OspfArea::NO_SUMMARY",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::NSSA_DEFAULT_ORIGINATE>().set(true);
    area.get<config::OspfArea::NSSA_NO_REDISTRIBUTION>().set(false);
    area.get<config::OspfArea::NO_SUMMARY>().set(true);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    const std::string out = writer.str();
    EXPECT_NE(out.find("nssa-default-originate\n"), std::string::npos);
    EXPECT_NE(out.find("no nssa-no-redistribution\n"), std::string::npos);
    EXPECT_NE(out.find("no-summary\n"), std::string::npos);
}

TEST(Internal_ConfigSerializerTest, PlaceholderTypeFieldSkippedNotCrashed)
{
    // Ospf::REDISTRIBUTE is declared std::nullptr_t (a registry TODO stub) --
    // formatValue has no overload for it, so it must still hit the "skip"
    // branch cleanly, with no grammar node for it at all. Distinguishes that
    // branch from the bool-only bug above: this one really has no way to
    // print and should stay silent, not crash on an empty CommandPathIndex.
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<config::Ospf::REDISTRIBUTE>().set(nullptr);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, EnumChangeNodePrintsBareKeyword)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "area", "description": "",
          "subcommands": [
            { "name": "<0-4294967295>", "description": "",
              "subcommands": [
                { "name": "stub", "description": "", "config": "OspfArea::AREA_TYPE",
                  "enum": "OspfAreaType::STUB",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] },
                { "name": "normal", "description": "", "config": "OspfArea::AREA_TYPE",
                  "enum": "OspfAreaType::NORMAL",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
          ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    // Only "stub" prints -- the leaf keyword already names the value, so no
    // trailing value token follows it the way a plain scalar's would.
    EXPECT_EQ(writer.str(), "area stub\n");
}

// ============================================================================
// ConfigSerializer -- bitmap fields
// ============================================================================

TEST(Internal_ConfigSerializerTest, BitMapPrintsEverySetMemberOnOneLine)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "stub", "description": "", "config": "Eigrp::STUB",
          "properties": ["recursive"],
          "subcommands": [
            { "name": "connected", "description": "", "config": "Eigrp::STUB",
              "enum": "EigrpStub::CONNECTED",
              "subcommands": [ { "name": "<cr>", "description": "" } ] },
            { "name": "summary", "description": "", "config": "Eigrp::STUB",
              "enum": "EigrpStub::SUMMARY",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::EigrpRegistry reg;
    types::EnumBitMap<config::EigrpStub> bits;
    bits.set(config::EigrpStub::CONNECTED);
    bits.set(config::EigrpStub::SUMMARY);
    reg.get<config::Eigrp::STUB>().set(bits);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Eigrp>(reg);

    // Enum declaration order is CONNECTED, RECEIVE_ONLY, REDISTRIBUTED,
    // STATIC, SUMMARY -- the bitmap walk visits in that order, so CONNECTED's
    // node supplies the shared "stub" keyword and SUMMARY appends its own leaf.
    EXPECT_EQ(writer.str(), "stub connected summary\n");
}

TEST(Internal_ConfigSerializerTest, BitMapSingleMemberPrintsOneLine)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "stub", "description": "", "config": "Eigrp::STUB",
          "properties": ["recursive"],
          "subcommands": [
            { "name": "receive-only", "description": "", "config": "Eigrp::STUB",
              "enum": "EigrpStub::RECEIVE_ONLY",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::EigrpRegistry reg;
    types::EnumBitMap<config::EigrpStub> bits;
    bits.set(config::EigrpStub::RECEIVE_ONLY);
    reg.get<config::Eigrp::STUB>().set(bits);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Eigrp>(reg);

    EXPECT_EQ(writer.str(), "stub receive-only\n");
}

// ============================================================================
// ConfigSerializer -- tuple-list fields (OSPF area range)
// ============================================================================

constexpr const char* AREA_RANGE_GRAMMAR = R"([
    { "name": "range", "description": "",
      "subcommands": [
        { "name": "A.B.C.D/nn", "description": "", "config": "OspfArea::RANGE::prefix",
          "subcommands": [
            { "name": "<cr>", "description": "" },
            { "name": "not-advertise", "description": "", "config": "OspfArea::RANGE::notAdvertise",
              "subcommands": [ { "name": "<cr>", "description": "" } ] },
            { "name": "cost", "description": "",
              "subcommands": [
                { "name": "<0-16777215>", "description": "", "config": "OspfArea::RANGE::cost",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
          ] }
      ] }
])";

TEST(Internal_ConfigSerializerTest, TupleListPrintsOneLinePerEntry)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::nullopt});
    area.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0xC0A80000, 16), true, std::optional<uint32_t>{100}});

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    const std::string out = writer.str();
    EXPECT_NE(out.find("range 10.0.0.0/8\n"), std::string::npos);
    EXPECT_NE(out.find("range 192.168.0.0/16 not-advertise cost 100\n"), std::string::npos);
}

TEST(Internal_ConfigSerializerTest, TupleListOmitsUnsetOptionalMember)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::nullopt});

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "range 10.0.0.0/8\n");
}

TEST(Internal_ConfigSerializerTest, TupleListOmitsFalseBoolMember)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::optional<uint32_t>{50}});

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "range 10.0.0.0/8 cost 50\n");
}

TEST(Internal_ConfigSerializerTest, TupleListEmptyListPrintsNothing)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    config::OspfAreaRegistry area;

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "");
}

// ============================================================================
// ConfigSerializer -- scalar field storing a tuple schema (OspfQueueDepth)
// ============================================================================

constexpr const char* QUEUE_DEPTH_GRAMMAR = R"([
    { "name": "hello-queue-depth", "description": "",
      "subcommands": [
        { "name": "unlimited", "description": "", "config": "Ospf::HELLO_QUEUE_DEPTH::unlimited",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "<1-4294967295>", "description": "", "config": "Ospf::HELLO_QUEUE_DEPTH::depth",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
      ] }
])";

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaPrintsMembersOnOneLine)
{
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    config::OspfRegistry reg;
    reg.get<config::Ospf::HELLO_QUEUE_DEPTH>().set(config::OspfQueueDepth{false, 500});

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "hello-queue-depth 500\n");
}

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaBoolMemberPrintsAlongsideValueMember)
{
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    config::OspfRegistry reg;
    reg.get<config::Ospf::HELLO_QUEUE_DEPTH>().set(config::OspfQueueDepth{true, 0});

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    // unlimited (bool, true) and depth (plain uint32_t, no "unset" state of
    // its own) both print on the tuple's one line -- unlike an optional or
    // bool member, a plain integer member has no absent value to omit, so it
    // prints even at 0. depth's own path is fully consumed as the line's
    // shared "hello-queue-depth" prefix (it carries no keyword of its own),
    // so only its bare value follows.
    EXPECT_EQ(writer.str(), "hello-queue-depth unlimited 0\n");
}

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaNotOverriddenPrintsNothing)
{
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    config::OspfRegistry reg;

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

// ============================================================================
// ConfigSerializer -- owned-list fields (areas, nested scopes)
// ============================================================================

constexpr const char* OSPF_PROCESS_GRAMMAR = R"([
    { "name": "router-id", "description": "",
      "subcommands": [
        { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
      ] },
    { "name": "area", "description": "",
      "subcommands": [
        { "name": "<0-4294967295>", "description": "", "config": "Ospf::AREA_CONFIGS",
          "subcommands": [
            { "name": "<cr>", "description": "" },
            { "name": "stub", "description": "", "config": "OspfArea::AREA_TYPE",
              "enum": "OspfAreaType::STUB",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
      ] }
])";

TEST(Internal_CommandPathIndexTest, HasOwnModeTrueForModeDeclaringRegistry)
{
    CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "registry": "Ospf", "commands": [
              { "name": "hello", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] }
        ] })"
    });
    CommandPathIndex index(tree);

    EXPECT_TRUE(index.hasOwnMode(config::registryIdV<config::Ospf>));
    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfArea>));
}

TEST(Internal_CommandPathIndexTest, HasOwnModeFalseWhenNoModeDeclaresIt)
{
    CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "commands": [
              { "name": "hello", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] }
        ] })"
    });
    CommandPathIndex index(tree);

    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::Ospf>));
    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfArea>));
}

TEST(Internal_ConfigSerializerTest, OwnedListWithNoOwnModePrintsFlatRestatingKey)
{
    // OspfArea is real production shape: every "area <N> ..." command is one
    // full line typed at the router-ospf prompt (see Ospf.json), never a
    // separate mode -- so this must print flat, restating "area 1" on every
    // line, the way real Cisco config actually reads. An indented "area
    // stub" under a bare "area 1" header is not valid input for this grammar.
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;
    reg.get<config::Ospf::ROUTER_ID>().set(16843009u); // 1.1.1.1 packed as a plain uint32_t
    auto* area1 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1);
    area1->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    // Field order follows OspfRegistry's own declared field order (the
    // registry's visit(i, ...) walk), not the order fields happen to appear
    // in this test's grammar -- AREA_CONFIGS is declared ahead of ROUTER_ID.
    EXPECT_EQ(writer.str(), "area 1 stub\nrouter-id 16843009\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListWithNoOwnModePrintsEveryChildOnItsOwnLine)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;
    auto* area0 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(0);
    area0->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);
    reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1); // left at defaults: contributes no line at all

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    // Area 1 has nothing overridden, and flat printing has no header line to
    // fall back on the way nested printing's "area 1\n" would -- an
    // all-default child key contributes nothing whatsoever.
    EXPECT_EQ(writer.str(), "area 0 stub\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListWithOwnModeStillPrintsNestedScope)
{
    // The general case: a registry that genuinely has its own grammar mode
    // (a real CLI sub-mode, e.g. BGP's neighbor sub-mode) keeps the original
    // header-plus-indent shape. Built from two synthetic modes directly
    // (rather than OSPF_PROCESS_GRAMMAR's single-mode helper) so OspfArea
    // has a mode of its own for this tree, proving the branch is a real
    // decision and not just "flat because nothing ever has a mode".
    CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "registry": "Ospf", "commands": [
              { "name": "area", "description": "", "subcommands": [
                { "name": "<0-4294967295>", "description": "", "config": "Ospf::AREA_CONFIGS",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
        ] })",
        R"({ "prompt": "(config-router-area)#", "registry": "OspfArea", "commands": [
              { "name": "stub", "description": "", "config": "OspfArea::AREA_TYPE",
                "enum": "OspfAreaType::STUB",
                "subcommands": [ { "name": "<cr>", "description": "" } ] }
        ] })"
    });
    auto [ownedTree, index] = indexTree(std::move(tree));

    config::OspfRegistry reg;
    auto* area1 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1);
    area1->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "area 1\n stub\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListEmptyPrintsNothing)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

// ============================================================================
// ConfigSerializer -- plain-value list fields (not tuple-schema elements)
// ============================================================================

TEST(Internal_ConfigSerializerTest, PlainValueListPrintsOneLinePerElement)
{
    // Regression: the grammar spells an interface as a type keyword plus a
    // number, matching Variables.json's real "interface" definition
    // ("GigabitEthernet" then "<Type>", both binding the field) -- but
    // formatValue(InterfaceKey) already reconstructs both tokens on its own.
    // Without CommandPath.hpp excluding a recognized interface-type keyword
    // the same way it excludes a placeholder, this printed the type name
    // twice: "passive-interface GigabitEthernet GigabitEthernet 0".
    auto [tree, index] = buildIndexed(R"([
        { "name": "passive-interface", "description": "",
          "subcommands": [
            { "name": "GigabitEthernet", "description": "", "config": "Ospf::PASSIVE_INTERFACES",
              "subcommands": [
                { "name": "<0>", "description": "", "config": "Ospf::PASSIVE_INTERFACES",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<config::Ospf::PASSIVE_INTERFACES>().add(
        interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 0.0f));
    reg.get<config::Ospf::PASSIVE_INTERFACES>().add(
        interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1.0f));

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    const std::string out = writer.str();
    EXPECT_NE(out.find("passive-interface GigabitEthernet 0\n"), std::string::npos);
    EXPECT_NE(out.find("passive-interface GigabitEthernet 1\n"), std::string::npos);
}

// ============================================================================
// ConfigSerializer -- full multi-field integration
// ============================================================================

TEST(Internal_ConfigSerializerTest, FullOspfProcessRoundTripsToExpectedText)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "area", "description": "",
          "subcommands": [
            { "name": "<0-4294967295>", "description": "", "config": "Ospf::AREA_CONFIGS",
              "subcommands": [
                { "name": "<cr>", "description": "" },
                { "name": "stub", "description": "", "config": "OspfArea::AREA_TYPE",
                  "enum": "OspfAreaType::STUB",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] },
                { "name": "range", "description": "",
                  "subcommands": [
                    { "name": "A.B.C.D/nn", "description": "", "config": "OspfArea::RANGE::prefix",
                      "subcommands": [
                        { "name": "<cr>", "description": "" },
                        { "name": "cost", "description": "",
                          "subcommands": [
                            { "name": "<0-16777215>", "description": "", "config": "OspfArea::RANGE::cost",
                              "subcommands": [ { "name": "<cr>", "description": "" } ] }
                          ] }
                      ] }
                  ] }
              ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<config::Ospf::ROUTER_ID>().set(33686018u); // 2.2.2.2 packed as a plain uint32_t

    auto* area1 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1);
    area1->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);
    area1->get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::optional<uint32_t>{10}});

    ConfigWriter writer;
    ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    // OspfArea has no mode of its own in this grammar (matching real
    // production Ospf.json), so each area command is flat and restates
    // "area 1" -- real Cisco config, not an indented sub-mode block. Field
    // order (area before router-id) follows OspfRegistry's own declared
    // field order, not the grammar's.
    EXPECT_EQ(writer.str(),
        "area 1 stub\n"
        "area 1 range 10.0.0.0/8 cost 10\n"
        "router-id 33686018\n");
}
