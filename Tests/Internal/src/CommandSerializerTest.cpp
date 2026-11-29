// CommandSerializerTest.cpp

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

#include <command/tree/CommandTree.h>
#include <command/tree/TreeCompiler.h>
#include <command/tree/nodes/Command.h>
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

cli::tree::CommandTree buildCommands(const std::string& commandsArray)
{
    TempGrammarDir dir;
    dir.write("Mode0",
        "{\n  \"prompt\": \"(config-router)#\",\n"
        "  \"commands\": " + commandsArray + "\n}");
    return cli::tree::CommandTree(cli::tree::compiler::flattenDir(dir.path()));
}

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

cli::tree::CommandTree buildModes(std::initializer_list<std::string> modeFiles)
{
    TempGrammarDir dir;
    size_t n = 0;
    for (const std::string& modeJson : modeFiles)
        dir.write("Mode" + std::to_string(n++), modeJson);
    return cli::tree::CommandTree(cli::tree::compiler::flattenDir(dir.path()));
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

        const size_t depth = words.node.depth();

        if (best == config::NO_COMMAND_INDEX || depth > bestDepth)
        {
            best = words.node.nodeIndex();
            bestDepth = depth;
        }
    }

    return best;
}

// The node at @p path below the first mode's root, by name; children are sorted, so a test names its path rather than counting.
uint32_t nodeByPath(const cli::tree::CommandTree& tree, std::initializer_list<std::string_view> path)
{
    cli::tree::Command at = tree.modeEntry(0).commands();
    for (std::string_view word : path)
    {
        size_t i = 0;
        while (i < at.size() && at.at(i).name() != word) ++i;
        if (i == at.size()) return config::NO_COMMAND_INDEX;
        at = at.at(i);
    }
    return at.nodeIndex();
}
}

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
    interface::InterfaceKey key(interface::InterfaceType::GIGABIT_ETHERNET, 0.5f);
    EXPECT_EQ(config::serializer::formatValue(key), "GigabitEthernet 0.5");
}

TEST(Internal_ValueFormatTest, FormatEnumMember)
{
    EXPECT_EQ(config::serializer::formatValue(config::OspfAreaType::STUB), "STUB");
    EXPECT_EQ(config::serializer::formatValue(config::OspfAreaType::NORMAL), "NORMAL");
}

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

    const uint16_t regId = config::registryIdV<config::OspfRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfRegistry, &config::OspfRegistry::ROUTER_ID>));

    config::serializer::CommandWords words = index.lookup(fieldId);
    ASSERT_EQ(words.words.size(), 1u);
    EXPECT_EQ(words.words[0], "router-id");
}

TEST(Internal_CommandPathIndexTest, FirstSeenWinsOnDuplicateBinding)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "nssa-default-originate-alias", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    const uint16_t regId = config::registryIdV<config::OspfAreaRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::NSSA_DEFAULT_ORIGINATE>));

    config::serializer::CommandWords words = index.lookup(fieldId);
    ASSERT_EQ(words.words.size(), 1u);
    EXPECT_EQ(words.words[0], "nssa-default-originate");
}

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
    ser.serialize<config::OspfRegistry>(reg);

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
    reg.get<&config::OspfRegistry::ROUTER_ID>().set(16843009u); // 1.1.1.1 packed as a plain uint32_t

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "router-id 16843009\n");
}

TEST(Internal_ConfigSerializerTest, UnsetOptionalFieldPrintsItsNoForm)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "process-id", "description": "", "config": "Ospf::PROCESS_ID",
          "subcommands": [
            { "name": "<1-65535>", "description": "", "config": "Ospf::PROCESS_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<&config::OspfRegistry::PROCESS_ID>().setDefault(); // what `no process-id` / `default process-id` does

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "no process-id\n");
}

TEST(Internal_ConfigSerializerTest, StillInheritedOptionalFieldPrintsNothing)
{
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
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, BoolTrueOmitsNegation)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<&config::OspfAreaRegistry::NSSA_DEFAULT_ORIGINATE>().set(true);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    EXPECT_EQ(writer.str(), "nssa-default-originate\n");
}

TEST(Internal_ConfigSerializerTest, BoolFalsePrependsNo)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<&config::OspfAreaRegistry::NSSA_DEFAULT_ORIGINATE>().set(false);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    EXPECT_EQ(writer.str(), "no nssa-default-originate\n");
}

TEST(Internal_ConfigSerializerTest, MultipleBoolFieldsAllSerializeIndependently)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "nssa-default-originate", "description": "", "config": "OspfArea::NSSA_DEFAULT_ORIGINATE",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "nssa-no-redistribution", "description": "", "config": "OspfArea::NSSA_NO_REDISTRIBUTION",
          "subcommands": [ { "name": "<cr>", "description": "" } ] },
        { "name": "no-summary", "description": "", "config": "OspfArea::NO_SUMMARY",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
    ])");

    config::OspfAreaRegistry area;
    area.get<&config::OspfAreaRegistry::NSSA_DEFAULT_ORIGINATE>().set(true);
    area.get<&config::OspfAreaRegistry::NSSA_NO_REDISTRIBUTION>().set(false);
    area.get<&config::OspfAreaRegistry::NO_SUMMARY>().set(true);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    const std::string out = writer.str();
    EXPECT_NE(out.find("nssa-default-originate\n"), std::string::npos);
    EXPECT_NE(out.find("no nssa-no-redistribution\n"), std::string::npos);
    EXPECT_NE(out.find("no-summary\n"), std::string::npos);
}

TEST(Internal_ConfigSerializerTest, PlaceholderTypeFieldSkippedNotCrashed)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "router-id", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [
            { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
    ])");

    config::OspfRegistry reg;
    reg.get<&config::OspfRegistry::REDISTRIBUTE>().set(nullptr);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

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
    area.get<&config::OspfAreaRegistry::AREA_TYPE>().set(config::OspfAreaType::STUB);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    EXPECT_EQ(writer.str(), "area stub\n");
}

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
    reg.get<&config::EigrpRegistry::STUB>().set(bits);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::EigrpRegistry>(reg);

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
    reg.get<&config::EigrpRegistry::STUB>().set(bits);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::EigrpRegistry>(reg);

    EXPECT_EQ(writer.str(), "stub receive-only\n");
}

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
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfAreaRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>));

    config::OspfAreaRegistry bare;
    bare.get<&config::OspfAreaRegistry::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::nullopt},
        deepestTupleNode(index, fieldId, { config::findTupleMember<config::OspfAreaRange>(utils::tokenHash("prefix")) }));

    config::OspfAreaRegistry chained;
    chained.get<&config::OspfAreaRegistry::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0xC0A80000, 16), true, std::optional<uint32_t>{100}},
        nodeByPath(*tree, { "range", "A.B.C.D/nn", "not-advertise", "cost", "<0-16777215>" }));

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(bare);
    ser.serialize<config::OspfAreaRegistry>(chained);

    const std::string out = writer.str();
    EXPECT_NE(out.find("range 10.0.0.0/8\n"), std::string::npos);
    EXPECT_NE(out.find("range 192.168.0.0/16 not-advertise cost 100\n"), std::string::npos);
}

TEST(Internal_ConfigSerializerTest, TupleListOmitsUnsetOptionalMember)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfAreaRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { config::findTupleMember<config::OspfAreaRange>(utils::tokenHash("prefix")) });

    config::OspfAreaRegistry area;
    area.get<&config::OspfAreaRegistry::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::nullopt}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    EXPECT_EQ(writer.str(), "range 10.0.0.0/8\n");
}

TEST(Internal_ConfigSerializerTest, TupleListOmitsFalseBoolMember)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfAreaRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { config::findTupleMember<config::OspfAreaRange>(utils::tokenHash("cost")) });

    config::OspfAreaRegistry area;
    area.get<&config::OspfAreaRegistry::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::optional<uint32_t>{50}}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    EXPECT_EQ(writer.str(), "range 10.0.0.0/8 cost 50\n");
}

TEST(Internal_ConfigSerializerTest, TupleListEmptyListPrintsNothing)
{
    auto [tree, index] = buildIndexed(AREA_RANGE_GRAMMAR);

    config::OspfAreaRegistry area;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfAreaRegistry>(area);

    EXPECT_EQ(writer.str(), "");
}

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

    const uint16_t regId = config::registryIdV<config::OspfRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfRegistry, &config::OspfRegistry::HELLO_QUEUE_DEPTH>));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { config::findTupleMember<config::OspfQueueDepth>(utils::tokenHash("depth")) });

    config::OspfRegistry reg;
    reg.get<&config::OspfRegistry::HELLO_QUEUE_DEPTH>().set(config::OspfQueueDepth{false, 500}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "hello-queue-depth 500\n");
}

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaBoolMemberPrintsOnItsOwn)
{
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    const uint16_t regId = config::registryIdV<config::OspfRegistry>;
    const uint32_t fieldId = cli::tree::CommandNode::packConfig(
        regId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfRegistry, &config::OspfRegistry::HELLO_QUEUE_DEPTH>));
    const uint32_t cmdIdx = deepestTupleNode(index, fieldId,
        { config::findTupleMember<config::OspfQueueDepth>(utils::tokenHash("unlimited")) });

    config::OspfRegistry reg;
    reg.get<&config::OspfRegistry::HELLO_QUEUE_DEPTH>().set(config::OspfQueueDepth{true, 0}, cmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "hello-queue-depth unlimited\n");
}

TEST(Internal_ConfigSerializerTest, ScalarTupleSchemaNotOverriddenPrintsNothing)
{
    auto [tree, index] = buildIndexed(QUEUE_DEPTH_GRAMMAR);

    config::OspfRegistry reg;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "");
}

constexpr const char* OSPF_PROCESS_GRAMMAR = R"([
    { "name": "router-id", "description": "",
      "subcommands": [
        { "name": "<1-4294967295>", "description": "", "config": "Ospf::ROUTER_ID",
          "subcommands": [ { "name": "<cr>", "description": "" } ] }
      ] },
    { "name": "area", "description": "",
      "subcommands": [
        { "name": "<0-4294967295>", "description": "", "traverse": "Ospf::AREA_CONFIGS",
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

    EXPECT_TRUE(index.hasOwnMode(config::registryIdV<config::OspfRegistry>));
    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfAreaRegistry>));
}

TEST(Internal_CommandPathIndexTest, HasOwnModeFalseWhenNoModeDeclaresIt)
{
    cli::tree::CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "commands": [
              { "name": "hello", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] }
        ] })"
    });
    config::serializer::CommandPathIndex index(tree);

    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfRegistry>));
    EXPECT_FALSE(index.hasOwnMode(config::registryIdV<config::OspfAreaRegistry>));
}

TEST(Internal_ConfigSerializerTest, OwnedListWithNoOwnModePrintsFlatRestatingKey)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;
    reg.get<&config::OspfRegistry::ROUTER_ID>().set(16843009u); // 1.1.1.1 packed as a plain uint32_t
    auto* area1 = reg.get<&config::OspfRegistry::AREA_CONFIGS>().emplaceBack(1);
    area1->get<&config::OspfAreaRegistry::AREA_TYPE>().set(config::OspfAreaType::STUB);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "area 1 stub\nrouter-id 16843009\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListWithNoOwnModePrintsEveryChildOnItsOwnLine)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;
    auto* area0 = reg.get<&config::OspfRegistry::AREA_CONFIGS>().emplaceBack(0);
    area0->get<&config::OspfAreaRegistry::AREA_TYPE>().set(config::OspfAreaType::STUB);
    reg.get<&config::OspfRegistry::AREA_CONFIGS>().emplaceBack(1); // left at defaults: contributes no line at all

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "area 0 stub\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListEmptyKeyDoesNotLeaveATrailingSpace)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "address-family", "description": "",
          "subcommands": [
            { "name": "ipv4", "description": "", "traverse": "EigrpNamed::V4_INSTANCES",
              "subcommands": [
                { "name": "shutdown", "description": "", "config": "Eigrp::SHUTDOWN",
                  "subcommands": [ { "name": "<cr>", "description": "" } ] },
                { "name": "<cr>", "description": "" }
              ] }
          ] }
    ])");

    config::EigrpNamedRegistry reg;
    reg.get<&config::EigrpNamedRegistry::V4_INSTANCES>().emplaceBack("")->get<&config::EigrpRegistry::SHUTDOWN>().set(true);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::EigrpNamedRegistry>(reg);

    EXPECT_EQ(writer.str(), "address-family ipv4 shutdown\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListWithOwnModeStillPrintsNestedScope)
{
    cli::tree::CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "registry": "Ospf", "commands": [
              { "name": "area", "description": "", "subcommands": [
                { "name": "<0-4294967295>", "description": "", "traverse": "Ospf::AREA_CONFIGS",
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
    auto* area1 = reg.get<&config::OspfRegistry::AREA_CONFIGS>().emplaceBack(1);
    area1->get<&config::OspfAreaRegistry::AREA_TYPE>().set(config::OspfAreaType::STUB);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(), "area 1\n stub\n");
}

TEST(Internal_ConfigSerializerTest, OwnedListEmptyPrintsNothing)
{
    auto [tree, index] = buildIndexed(OSPF_PROCESS_GRAMMAR);

    config::OspfRegistry reg;

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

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
    reg.get<&config::NdpRegistry::BASE>().get().get<&config::NdpBaseRegistry::CACHE_EXPIRE>().set(7200);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::NdpRegistry>(reg);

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
    ser.serialize<config::NdpRegistry>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, OptionalRegistryContainerNeverAllocatedPrintsNothing)
{
    auto [tree, index] = buildIndexed(R"([
        { "name": "address-family", "description": "",
          "subcommands": [
            { "name": "ipv4", "description": "", "traverse": "BgpAfVrf::IPV4_UNICAST",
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
    ser.serialize<config::BgpAfVrfRegistry>(reg);

    EXPECT_EQ(writer.str(), "");
}

TEST(Internal_ConfigSerializerTest, OptionalRegistryContainerAllocatedPrintsNestedScope)
{
    cli::tree::CommandTree tree = buildModes({
        R"({ "prompt": "(config-router)#", "registry": "BgpAfVrf", "commands": [
              { "name": "address-family", "description": "", "subcommands": [
                { "name": "ipv4", "description": "", "traverse": "BgpAfVrf::IPV4_UNICAST",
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
    reg.get<&config::BgpAfVrfRegistry::IPV4_UNICAST>().get()
       .get<&config::BgpAddressFamilyRegistry::MAXIMUM_PATHS_EBGP>().set(4);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::BgpAfVrfRegistry>(reg);

    EXPECT_EQ(writer.str(), "address-family ipv4\n maximum-paths 4\n");
}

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
    reg.get<&config::OspfRegistry::PASSIVE_INTERFACES>().add(
        interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 0.0f));
    reg.get<&config::OspfRegistry::PASSIVE_INTERFACES>().add(
        interface::InterfaceKey(interface::InterfaceType::GIGABIT_ETHERNET, 1.0f));

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    const std::string out = writer.str();
    EXPECT_NE(out.find("passive-interface GigabitEthernet 0\n"), std::string::npos);
    EXPECT_NE(out.find("passive-interface GigabitEthernet 1\n"), std::string::npos);
}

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
            { "name": "<0-4294967295>", "description": "", "traverse": "Ospf::AREA_CONFIGS",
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

    const uint16_t areaRegId = config::registryIdV<config::OspfAreaRegistry>;
    const uint32_t rangeFieldId = cli::tree::CommandNode::packConfig(
        areaRegId, static_cast<uint32_t>(config::refl::fieldIndexV<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>));
    const uint32_t rangeCmdIdx = deepestTupleNode(index, rangeFieldId,
        { config::findTupleMember<config::OspfAreaRange>(utils::tokenHash("cost")) });

    config::OspfRegistry reg;
    reg.get<&config::OspfRegistry::ROUTER_ID>().set(33686018u); // 2.2.2.2 packed as a plain uint32_t

    auto* area1 = reg.get<&config::OspfRegistry::AREA_CONFIGS>().emplaceBack(1);
    area1->get<&config::OspfAreaRegistry::AREA_TYPE>().set(config::OspfAreaType::STUB);
    area1->get<&config::OspfAreaRegistry::RANGE>().add(
        config::OspfAreaRange{types::IPv4Prefix(0x0A000000, 8), false, std::optional<uint32_t>{10}}, rangeCmdIdx);

    config::serializer::ConfigWriter writer;
    config::serializer::ConfigSerializer ser(index, writer);
    ser.serialize<config::OspfRegistry>(reg);

    EXPECT_EQ(writer.str(),
        "area 1 stub\n"
        "area 1 range 10.0.0.0/8 cost 10\n"
        "router-id 33686018\n");
}
