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
#include <registry/config/interface/NdpRegistry.h>
#include <registry/config/router/BgpRegistry.h>
#include <registry/config/router/EigrpRegistry.h>
#include <registry/config/router/OspfRegistry.h>
#include <registry/serializer/CommandPath.hpp>
#include <registry/serializer/ConfigSerializer.hpp>
#include <registry/serializer/ConfigWriter.hpp>
#include <registry/serializer/ValueFormat.hpp>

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
cli::tree::CommandTree buildCommands(const std::string& commandsArray)
{
    TempGrammarDir dir;
    dir.write("Mode0",
        "{\n  \"prompt\": \"(config-router)#\",\n"
        "  \"commands\": " + commandsArray + "\n}");
    return cli::tree::CommandTree(cli::tree::parser::flattenDir(dir.path()));
}

// Builds the tree and indexes it in one step, since every test needs both.
//
// config::serializer::CommandPathIndex keeps a pointer into the tree it was built from
// (CommandPath.hpp's sourceTree), captured once at construction. The tree
// therefore has to sit at a stable address before indexing starts and stay
// there afterward -- returning a cli::tree::CommandTree by value (even via a structured
// binding, which still move-constructs the bound object) would leave
// sourceTree pointing at a since-relocated cli::tree::CommandTree. Heap-allocating it
// sidesteps that: the cli::tree::CommandTree object itself never moves again once
// built, only the owning pointer returned alongside the index does.
std::pair<std::unique_ptr<cli::tree::CommandTree>, config::serializer::CommandPathIndex> buildIndexed(const std::string& commandsArray)
{
    auto tree = std::make_unique<cli::tree::CommandTree>(buildCommands(commandsArray));
    config::serializer::CommandPathIndex index(*tree);
    return {std::move(tree), std::move(index)};
}

// Wraps a pre-built cli::tree::CommandTree with its index, same lifetime contract as buildIndexed.
std::pair<std::unique_ptr<cli::tree::CommandTree>, config::serializer::CommandPathIndex> indexTree(cli::tree::CommandTree tree)
{
    auto owned = std::make_unique<cli::tree::CommandTree>(std::move(tree));
    config::serializer::CommandPathIndex index(*owned);
    return {std::move(owned), std::move(index)};
}

// Builds a tree from one or more complete mode-file JSON objects, for cases that need
// to control a mode's "registry" key directly (buildCommands's fixed template omits it).
cli::tree::CommandTree buildModes(std::initializer_list<std::string> modeFiles)
{
    TempGrammarDir dir;
    size_t n = 0;
    for (const std::string& modeJson : modeFiles)
        dir.write("Mode" + std::to_string(n++), modeJson);
    return cli::tree::CommandTree(cli::tree::parser::flattenDir(dir.path()));
}

uint32_t deepestTupleNode(const config::serializer::CommandPathIndex& index,
                          uint32_t fieldId, std::initializer_list<uint16_t> members)
{
    uint32_t best = config::NO_COMMAND_INDEX;
    size_t bestDepth = 0;

    for (uint16_t member : members)
    {
        config::serializer::CommandWords words = index.lookupTupleMember(fieldId, member);
        if (!words.node) continue;

        size_t depth = 0;
        for (cli::tree::Command c = words.node; c; c = c.parent()) ++depth;

        if (best == config::NO_COMMAND_INDEX || depth > bestDepth)
        {
            best = words.node.nodeIndex();
            bestDepth = depth;
        }
    }

    return best;
}
}

// ============================================================================
// config::serializer::ConfigWriter
// ============================================================================

TEST(Internal_ConfigWriterTest, SingleLineWrite)
{
    config::serializer::ConfigWriter writer;
    writer.line("router ospf 1");

    EXPECT_EQ(writer.str(), "router ospf 1\n");
}

TEST(Internal_ConfigWriterTest, MultipleLines)
{
    config::serializer::ConfigWriter writer;
    writer.line("router ospf 1");
    writer.line("area 0 range 10.0.0.0 255.255.255.0");

    EXPECT_EQ(writer.str(), "router ospf 1\narea 0 range 10.0.0.0 255.255.255.0\n");
}

TEST(Internal_ConfigWriterTest, IndentedScope)
{
    config::serializer::ConfigWriter writer;
    writer.line("router ospf 1");
    {
        config::serializer::ConfigWriter::Scope scope = writer.scope();
        writer.line("area 0 range 10.0.0.0 255.255.255.0");
    }
    writer.line("router bgp 65000");

    EXPECT_EQ(writer.str(),
        "router ospf 1\n area 0 range 10.0.0.0 255.255.255.0\nrouter bgp 65000\n");
}

TEST(Internal_ConfigWriterTest, NestedScopes)
{
    config::serializer::ConfigWriter writer;
    writer.line("router ospf 1");
    {
        config::serializer::ConfigWriter::Scope s1 = writer.scope();
        writer.line("area 1");
        {
            config::serializer::ConfigWriter::Scope s2 = writer.scope();
            writer.line("range 10.0.0.0 255.255.255.0");
        }
    }

    EXPECT_EQ(writer.str(), "router ospf 1\n area 1\n  range 10.0.0.0 255.255.255.0\n");
}

TEST(Internal_ConfigWriterTest, CustomIndentWidth)
{
    config::serializer::ConfigWriter writer(4);
    writer.line("router ospf 1");
    {
        config::serializer::ConfigWriter::Scope scope = writer.scope();
        writer.line("area 0");
    }

    EXPECT_EQ(writer.str(), "router ospf 1\n    area 0\n");
}

TEST(Internal_ConfigWriterTest, BlankLineInsertion)
{
    config::serializer::ConfigWriter writer;
    writer.line("router ospf 1");
    writer.blank();
    writer.line("router bgp 65000");

    EXPECT_EQ(writer.str(), "router ospf 1\n\nrouter bgp 65000\n");
}

TEST(Internal_ConfigWriterTest, VectorOfWordsJoin)
{
    config::serializer::ConfigWriter writer;
    writer.line(std::vector<std::string>{"ip", "address", "10.0.0.1"});

    EXPECT_EQ(writer.str(), "ip address 10.0.0.1\n");
}

TEST(Internal_ConfigWriterTest, ScopePopRestoresDepth)
{
    config::serializer::ConfigWriter writer;
    writer.line("level 0");
    {
        config::serializer::ConfigWriter::Scope s = writer.scope();
        writer.line("level 1");
    }
    writer.line("back to level 0");

    EXPECT_EQ(writer.str(), "level 0\n level 1\nback to level 0\n");
}

TEST(Internal_ConfigWriterTest, DepthBoundary)
{
    config::serializer::ConfigWriter writer;
    writer.pop();
    writer.pop();
    writer.line("depth should not go negative");

    EXPECT_EQ(writer.str(), "depth should not go negative\n");
}

TEST(Internal_ConfigWriterTest, Take)
{
    config::serializer::ConfigWriter writer;
    writer.line("test");

    std::string taken = writer.take();
    EXPECT_EQ(taken, "test\n");
    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigWriterTest, ZeroIndentWidth)
{
    config::serializer::ConfigWriter writer(0);
    writer.line("root");
    {
        config::serializer::ConfigWriter::Scope scope = writer.scope();
        writer.line("child");
    }

    EXPECT_EQ(writer.str(), "root\nchild\n");
}

TEST(Internal_ConfigWriterTest, DeepNestedScopes)
{
    // Scope is move-only RAII, so depth is driven with push()/pop() directly
    // rather than holding a vector of live scopes.
    config::serializer::ConfigWriter writer;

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
    EXPECT_EQ(config::serializer::formatValue(uint32_t(42)), "42");
    EXPECT_EQ(config::serializer::formatValue(uint32_t(0)), "0");
    EXPECT_EQ(config::serializer::formatValue(int32_t(-42)), "-42");
    EXPECT_EQ(config::serializer::formatValue(uint8_t(255)), "255");
    EXPECT_EQ(config::serializer::formatValue(int8_t(-128)), "-128");
    EXPECT_EQ(config::serializer::formatValue(uint16_t(1234)), "1234");
}

TEST(Internal_ValueFormatTest, FormatString)
{
    EXPECT_EQ(config::serializer::formatValue(std::string("hello")), "hello");
    std::string_view sv = "test";
    EXPECT_EQ(config::serializer::formatValue(sv), "test");
}

TEST(Internal_ValueFormatTest, FormatIPv4Address)
{
    EXPECT_EQ(config::serializer::formatValue(types::IPv4Address(0xC0A80101)), "192.168.1.1");
    EXPECT_EQ(config::serializer::formatValue(types::IPv4Address(uint32_t{0})), "0.0.0.0");
    EXPECT_EQ(config::serializer::formatValue(types::IPv4Address(~uint32_t{0})), "255.255.255.255");
}

TEST(Internal_ValueFormatTest, FormatIPv4Prefix)
{
    EXPECT_EQ(config::serializer::formatValue(types::IPv4Prefix(0x0A000000, 8)), "10.0.0.0/8");
    EXPECT_EQ(config::serializer::formatValue(types::IPv4Prefix(0xC0A80101, 32)), "192.168.1.1/32");
}

TEST(Internal_ValueFormatTest, FormatBoolIsDeleted)
{
    // config::serializer::formatValue(bool) is a hard =delete rather than SFINAE'd away, so a
    // bool argument is a compile error at the call site -- checked here via
    // the serializer's own config::serializer::SerializableScalar concept, which is what
    // actually gates a bool field away from the generic "path + value" path.
    EXPECT_FALSE(config::serializer::SerializableScalar<bool>);
    EXPECT_TRUE(config::serializer::SerializableScalar<uint32_t>);
}

TEST(Internal_ValueFormatTest, FormatInterfaceKey)
{
    interface::InterfaceKey key(interface::InterfaceType::GIGABIT_ETHERNET, 0.0f);
    EXPECT_EQ(config::serializer::formatValue(key), "GigabitEthernet 0");
}

TEST(Internal_ValueFormatTest, FormatInterfaceKeySubInterface)
{
    // The sub-interface number is fixed-point at 1/256 (encodeInterfaceKey),
    // so only a multiple of 1/256 round-trips exactly through config::serializer::formatValue --
    // 0.5 (128/256) does; 0.1 does not (it prints as 0.097656).
    interface::InterfaceKey key(interface::InterfaceType::GIGABIT_ETHERNET, 0.5f);
    EXPECT_EQ(config::serializer::formatValue(key), "GigabitEthernet 0.5");
}

TEST(Internal_ValueFormatTest, FormatEnumMember)
{
    EXPECT_EQ(config::serializer::formatValue(config::OspfAreaType::STUB), "stub");
    EXPECT_EQ(config::serializer::formatValue(config::OspfAreaType::NORMAL), "normal");
}

// ============================================================================
// config::serializer::CommandPathIndex
// ============================================================================

TEST(Internal_CommandPathIndexTest, LookupUnknownFieldReturnsEmpty)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "hostname", "description": "", "config": "Ospf::HELLO_QUEUE_DEPTH::depth",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::serializer::CommandWords words = index.lookup(cli::tree::CommandNode::packConfig(9999, 0));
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
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::Ospf::ROUTER_ID));

    config::serializer::CommandWords words = index.lookup(fieldId);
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
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::OspfArea::NSSA_DEFAULT_ORIGINATE));

    config::serializer::CommandWords words = index.lookup(fieldId);
    ASSERT_EQ(words.words.size(), 1u);
    EXPECT_EQ(words.words[0], "nssa-default-originate");
}

// ============================================================================
// config::serializer::ConfigSerializer -- scalar fields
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
    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "router-id 16843009\n");
}

TEST(Internal_ConfigSerializerTest, UnsetOptionalFieldPrintsItsNoForm)
{
    // Regression: overridden() is true for both CANNED and UNSET (anything
    // but INHERIT) -- correctly, since an UNSET field was explicitly reset
    // via `no`/`default` and that reset belongs in the output. But
    // OptionalAtomicFieldAccessor::load() is documented CANNED-only (an
    // assert catches a violation in a debug build) and ValueFieldAccessor's
    // backing pointer is null until the first set(), so serializeScalar
    // calling load() unconditionally once overridden() passed used to abort
    // or null-deref on exactly the field state this test creates.
    auto [tree, index] = buildIndexed(R"([
        { "name": "process-id", "description": "", "config": "Ospf::PROCESS_ID",
          "subcommands": [
            { "name": "<1-65535>", "description": "", "config": "Ospf::PROCESS_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<config::Ospf::PROCESS_ID>().setDefault(); // what `no process-id` / `default process-id` does

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "no process-id\n");
}

TEST(Internal_ConfigSerializerTest, StillInheritedOptionalFieldPrintsNothing)
{
    // The other half of the same distinction: a field that was never touched
    // stays INHERIT, not UNSET, and overridden() must still exclude it.
    auto [tree, index] = buildIndexed(R"([
        { "name": "process-id", "description": "", "config": "Ospf::PROCESS_ID",
          "subcommands": [
            { "name": "<1-65535>", "description": "", "config": "Ospf::PROCESS_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, BoolTrueOmitsNegation)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::NSSA_DEFAULT_ORIGINATE>().set(true);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "no nssa-default-originate\n");
}

TEST(Internal_ConfigSerializerTest, MultipleBoolFieldsAllSerializeIndependently)
{
    // Regression: serializeScalar's "no config::serializer::formatValue overload -> skip" branch
    // used to run before the bool check, so config::serializer::formatValue(bool)'s deliberate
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    const std::string out = writer.str();
    EXPECT_NE(out.find("nssa-default-originate\n"), std::string::npos);
    EXPECT_NE(out.find("no nssa-no-redistribution\n"), std::string::npos);
    EXPECT_NE(out.find("no-summary\n"), std::string::npos);
}

TEST(Internal_ConfigSerializerTest, PlaceholderTypeFieldSkippedNotCrashed)
{
    // Ospf::REDISTRIBUTE is declared std::nullptr_t (a registry TODO stub) --
    // config::serializer::formatValue has no overload for it, so it must still hit the "skip"
    // branch cleanly, with no grammar node for it at all. Distinguishes that
    // branch from the bool-only bug above: this one really has no way to
    // print and should stay silent, not crash on an empty config::serializer::CommandPathIndex.
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<config::Ospf::REDISTRIBUTE>().set(nullptr);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    // Only "stub" prints -- the leaf keyword already names the value, so no
    // trailing value token follows it the way a plain scalar's would.
    EXPECT_EQ(writer.str(), "area stub\n");
}

// ============================================================================
// config::serializer::ConfigSerializer -- bitmap fields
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Eigrp>(reg);

    EXPECT_EQ(writer.str(), "stub receive-only\n");
}

// ============================================================================
// config::serializer::ConfigSerializer -- tuple-list fields (OSPF area range)
// ============================================================================

// Matches real production shape (Ospf.json): "cost" is reachable both
// directly under the prefix and nested under "not-advertise", so
// "range A.B.C.D not-advertise cost N" is a real path this grammar accepts.
constexpr const char* AREA_RANGE_GRAMMAR = R"([
    { "name": "range", "description": "",
      "subcommands": [
        { "name": "A.B.C.D/nn", "description": "", "config": "OspfArea::RANGE::prefix",
          "subcommands": [
            { "name": "<cr>", "description": "" },
            { "name": "not-advertise", "description": "", "config": "OspfArea::RANGE::notAdvertise",
              "subcommands": [
                { "name": "<cr>", "description": "" },
                { "name": "cost", "description": "",
                  "subcommands": [
                    { "name": "<0-16777215>", "description": "", "config": "OspfArea::RANGE::cost",
                      "subcommands": [ { "name": "<cr>", "description": "" } ] }
                  ] }
              ] },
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
    // commandIndex is one node per field, not per entry (see writeTupleLine's
    // doc) -- every entry in a list prints through whichever node last wrote
    // any of them, so two entries needing genuinely different commandIndexes
    // (one bare, one with a chained not-advertise+cost) each get their own
    // registry instance here, the same way two different fields would each
    // carry their own provenance in production.
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfArea>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::OspfArea::RANGE));

    config::OspfAreaRegistry bare;
    bare.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::nullopt},
        deepestTupleNode(index, fieldId, { static_cast<uint16_t>(config::OspfAreaRange::Index::Index_prefix) }));

    config::OspfAreaRegistry chained;
    chained.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0xC0A80000, 16), true, std::optional<uint32_t>{100}},
        deepestTupleNode(index, fieldId, { static_cast<uint16_t>(config::OspfAreaRange::Index::Index_cost) }));

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(bare);
    ser.serialize<config::OspfArea>(chained);

    const std::string out = writer.str();
    EXPECT_NE(out.find("range 10.0.0.0/8\n"), std::string::npos);
    EXPECT_NE(out.find("range 192.168.0.0/16 not-advertise cost 100\n"), std::string::npos);
}

TEST(Internal_ConfigSerializerTest, TupleListOmitsUnsetOptionalMember)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfArea>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::OspfArea::RANGE));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { static_cast<uint16_t>(config::OspfAreaRange::Index::Index_prefix) });

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::nullopt}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "range 10.0.0.0/8\n");
}

TEST(Internal_ConfigSerializerTest, TupleListOmitsFalseBoolMember)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfArea>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::OspfArea::RANGE));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { static_cast<uint16_t>(config::OspfAreaRange::Index::Index_cost) });

    config::OspfAreaRegistry area;
    area.get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::optional<uint32_t>{50}}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "range 10.0.0.0/8 cost 50\n");
}

TEST(Internal_ConfigSerializerTest, TupleListEmptyListPrintsNothing)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    config::OspfAreaRegistry area;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfArea>(area);

    EXPECT_EQ(writer.str(), "");
}

// ============================================================================
// config::serializer::ConfigSerializer -- scalar field storing a tuple schema (OspfQueueDepth)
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

    const uint16_t regId = config::registryIdV<config::Ospf>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::Ospf::HELLO_QUEUE_DEPTH));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { static_cast<uint16_t>(config::OspfQueueDepth::Index::Index_depth) });

    config::OspfRegistry reg;
    reg.get<config::Ospf::HELLO_QUEUE_DEPTH>().set(config::OspfQueueDepth{false, 500}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "hello-queue-depth 500\n");
}

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaBoolMemberPrintsOnItsOwn)
{
    // unlimited and depth are real alternatives (see production Ospf.json's
    // "queue-depth hello unlimited" vs "queue-depth hello <N>"), never both
    // set by one real command -- commandIndex has to point at unlimited's own
    // node for a bare "queue-depth hello unlimited" to resolve correctly, the
    // same way any other bool-only command does.
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::Ospf>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::Ospf::HELLO_QUEUE_DEPTH));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { static_cast<uint16_t>(config::OspfQueueDepth::Index::Index_unlimited) });

    config::OspfRegistry reg;
    reg.get<config::Ospf::HELLO_QUEUE_DEPTH>().set(config::OspfQueueDepth{true, 0}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "hello-queue-depth unlimited\n");
}

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaNotOverriddenPrintsNothing)
{
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    config::OspfRegistry reg;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

// ============================================================================
// config::serializer::ConfigSerializer -- owned-list fields (areas, nested scopes)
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
            { "name": "stub", "description": "", "config": "OspfArea::AREA_TYPE",
              "enum": "OspfAreaType::STUB",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
      ] }
])";

TEST(Internal_CommandPathIndexTest, HasOwnModeTrueForModeDeclaringRegistry)
{
    cli::tree::CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "registry": "Ospf", "commands": [
              { "name": "hello", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] }
        ] })"
    });
    config::serializer::CommandPathIndex index(tree);

    EXPECT_TRUE(index.hasOwnMode(config::registryIdV<config::Ospf>));
    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfArea>));
}

TEST(Internal_CommandPathIndexTest, HasOwnModeFalseWhenNoModeDeclaresIt)
{
    cli::tree::CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "commands": [
              { "name": "hello", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] }
        ] })"
    });
    config::serializer::CommandPathIndex index(tree);

    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::Ospf>));
    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfArea>));
}

TEST(Internal_ConfigSerializerTest, OwnedListWithNoOwnModePrintsFlatRestatingKey)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;
    reg.get<config::Ospf::ROUTER_ID>().set(16843009u); // 1.1.1.1 packed as a plain uint32_t
    auto* area1 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1);
    area1->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "area 1 stub\nrouter-id 16843009\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListWithNoOwnModePrintsEveryChildOnItsOwnLine)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;
    auto* area0 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(0);
    area0->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);
    reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1); // left at defaults: contributes no line at all

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "area 0 stub\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListEmptyKeyDoesNotLeaveATrailingSpace)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "address-family", "description": "",
          "subcommands": [
            { "name": "ipv4", "description": "", "config": "EigrpNamed::V4_INSTANCES",
              "subcommands": [
                { "name": "shutdown", "description": "", "config": "Eigrp::SHUTDOWN",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] },
                { "name": "<cr>", "description": "" }
              ] }
          ] }
    ])");

    config::EigrpNamedRegistry reg;
    reg.get<config::EigrpNamed::V4_INSTANCES>().emplaceBack("")->get<config::Eigrp::SHUTDOWN>().set(true);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::EigrpNamed>(reg);

    EXPECT_EQ(writer.str(), "address-family ipv4 shutdown\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListWithOwnModeStillPrintsNestedScope)
{
    cli::tree::CommandTree tree = buildModes({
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "area 1\n stub\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListEmptyPrintsNothing)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, RegistryContainerRecursesIntoOverriddenChildField)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "cache-expire", "description": "",
          "subcommands": [
            { "name": "<0-65535>", "description": "", "config": "NdpBase::CACHE_EXPIRE",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::NdpRegistry reg;
    reg.get<config::Ndp::BASE>().get().get<config::NdpBase::CACHE_EXPIRE>().set(7200);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ndp>(reg);

    EXPECT_EQ(writer.str(), "cache-expire 7200\n");
}

TEST(Internal_ConfigSerializerTest, RegistryContainerWithNothingOverriddenPrintsNothing)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "cache-expire", "description": "",
          "subcommands": [
            { "name": "<0-65535>", "description": "", "config": "NdpBase::CACHE_EXPIRE",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::NdpRegistry reg; // BASE is always allocated, but CACHE_EXPIRE is left at its default

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ndp>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, OptionalRegistryContainerNeverAllocatedPrintsNothing)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "address-family", "description": "",
          "subcommands": [
            { "name": "ipv4", "description": "", "config": "BgpAfVrf::IPV4_UNICAST",
              "subcommands": [
                { "name": "maximum-paths", "description": "",
                  "subcommands": [
                    { "name": "<1-32>", "description": "", "config": "BgpAddressFamily::MAXIMUM_PATHS_EBGP",
                      "subcommands": [ { "name": "<cr>", "description": "" } ] }
                  ] },
                { "name": "<cr>", "description": "" }
              ] }
          ] }
    ])");

    config::BgpAfVrfRegistry reg; // IPV4_UNICAST never entered

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::BgpAfVrf>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, OptionalRegistryContainerAllocatedPrintsNestedScope)
{
    cli::tree::CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "registry": "BgpAfVrf", "commands": [
              { "name": "address-family", "description": "", "subcommands": [
                { "name": "ipv4", "description": "", "config": "BgpAfVrf::IPV4_UNICAST",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
        ] })",
        R"({ "prompt": "(config-router-af)#", "registry": "BgpAddressFamily", "commands": [
              { "name": "maximum-paths", "description": "", "subcommands": [
                { "name": "<1-32>", "description": "", "config": "BgpAddressFamily::MAXIMUM_PATHS_EBGP",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] }
              ] }
        ] })"
    });
    auto [ownedTree, index] = indexTree(std::move(tree));

    config::BgpAfVrfRegistry reg;
    reg.get<config::BgpAfVrf::IPV4_UNICAST>().get()
       .get<config::BgpAddressFamily::MAXIMUM_PATHS_EBGP>().set(4);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::BgpAfVrf>(reg);

    EXPECT_EQ(writer.str(), "address-family ipv4\n maximum-paths 4\n");
}

// ============================================================================
// config::serializer::ConfigSerializer -- plain-value list fields (not tuple-schema elements)
// ============================================================================

TEST(Internal_ConfigSerializerTest, PlainValueListPrintsOneLinePerElement)
{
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

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    const std::string out = writer.str();
    EXPECT_NE(out.find("passive-interface GigabitEthernet 0\n"), std::string::npos);
    EXPECT_NE(out.find("passive-interface GigabitEthernet 1\n"), std::string::npos);
}

// ============================================================================
// config::serializer::ConfigSerializer -- full multi-field integration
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

    const uint16_t areaRegId = config::registryIdV<config::OspfArea>;
    const uint32_t rangeFieldId = cli::tree::CommandNode::packConfig(
        areaRegId, static_cast<uint32_t>(config::OspfArea::RANGE));
    const uint32_t rangeCmdIdx = deepestTupleNode(index, rangeFieldId,
        { static_cast<uint16_t>(config::OspfAreaRange::Index::Index_cost) });

    config::OspfRegistry reg;
    reg.get<config::Ospf::ROUTER_ID>().set(33686018u); // 2.2.2.2 packed as a plain uint32_t

    auto* area1 = reg.get<config::Ospf::AREA_CONFIGS>().emplaceBack(1);
    area1->get<config::OspfArea::AREA_TYPE>().set(config::OspfAreaType::STUB);
    area1->get<config::OspfArea::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::optional<uint32_t>{10}}, rangeCmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::Ospf>(reg);

    EXPECT_EQ(writer.str(),
        "area 1 stub\n"
        "area 1 range 10.0.0.0/8 cost 10\n"
        "router-id 33686018\n");
}
