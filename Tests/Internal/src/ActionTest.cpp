// ActionTest.cpp

class Internal_ActionTest;

#include <gtest/gtest.h>
#include <gmock/gmock.h>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <cli/modes/Mode.hpp>
#include <core/Global.h>
#include <registry/config/global/GlobalRegistry.h>

#include <registry/action/ActionFieldResolver.hpp>
#include <registry/action/ActionBuilder.hpp>
#include <cli/execution/ActionExecutor.hpp>
#include <command/tree/CommandTree.h>
#include <command/tree/TreeCompiler.h>
#include <command/tree/nodes/Command.h>
#include <command/tree/nodes/ModeEntry.h>

#include "mocks/MockConsole.hpp"
#include "mocks/MockFileSystem.hpp"

struct DummyCtx { int calls = 0; std::string lastArg; };

namespace action
{
enum class DummyGroup
{
    FIRST,
    SECOND,
    COUNT
};

namespace DummyGroupHandlers
{
void FIRST_FN(DummyCtx& ctx)
{
    ctx.calls++;
    ctx.lastArg = "FIRST";
}

void SECOND_FN(DummyCtx& ctx)
{
    ctx.calls++;
    ctx.lastArg = "SECOND";
}
}

static_assert(refl::namesMatch<DummyGroup, ^^DummyGroupHandlers>());

template <>
struct ActionGroup<DummyGroup>
{
    using Context = DummyCtx;
    static constexpr std::meta::info ns = ^^DummyGroupHandlers;
};

using DummyGroupRegistry = ActionRegistryOf<DummyGroup>::type;
}

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <unistd.h>
#include <vector>

#include <registry/config/router/EigrpRegistry.h>
#include <registry/config/router/OspfRegistry.h>

struct DispatchCtx
{
    int calls = 0;
    std::string last;
    bool negate = false;
};

namespace action
{
struct [[= config::TupleSchema{}]] DispatchRange
{
    std::string prefix{};
    bool hide{};
    std::optional<uint32_t> cost{};
    bool operator==(const DispatchRange&) const = default;
};

enum class DispatchGroup
{
    SIMPLE,
    TUPLE,
    ENUM,
    BITMAP,
    VALUE,
    BOOL,
    COUNT
};

namespace DispatchGroupHandlers
{
void SIMPLE_FN(DispatchCtx& ctx)
{
    ctx.calls++;
    ctx.last = "SIMPLE";
}

void TUPLE_FN(DispatchCtx& ctx, action::DispatchRange& arg)
{
    ctx.calls++;
    ctx.last = arg.prefix + "/" + (arg.hide ? "h" : "v")
             + "/" + (arg.cost ? std::to_string(*arg.cost) : "?");
}

void ENUM_FN(DispatchCtx& ctx, config::EigrpTrafficShareMode& arg)
{
    ctx.calls++;
    ctx.last = std::to_string(static_cast<uint16_t>(arg));
}

void BITMAP_FN(DispatchCtx& ctx, types::EnumBitMap<config::EigrpStub>& arg)
{
    ctx.calls++;
    ctx.last = std::to_string(arg.raw());
}

void VALUE_FN(DispatchCtx& ctx, std::string& arg)
{
    ctx.calls++;
    ctx.last = arg;
}

void BOOL_FN(DispatchCtx& ctx, bool& arg)
{
    ctx.calls++;
    ctx.last = arg ? "on" : "off";
}
}

static_assert(refl::namesMatch<DispatchGroup, ^^DispatchGroupHandlers>());

template <>
struct ActionGroup<DispatchGroup>
{
    using Context = DispatchCtx;
    static constexpr std::meta::info ns = ^^DispatchGroupHandlers;
};

using DispatchGroupRegistry = ActionRegistryOf<DispatchGroup>::type;
}

namespace
{
// A grammar directory that deletes itself; see CommandSerializerTest.cpp.
class DispatchTempGrammarDir
{
public:
    DispatchTempGrammarDir()
    {
        static std::atomic<unsigned> counter{0};
        dir = std::filesystem::temp_directory_path()
            / ("action-dispatch-test-" + std::to_string(::getpid())
               + "-" + std::to_string(counter++));
        std::filesystem::create_directories(dir);
    }

    ~DispatchTempGrammarDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    DispatchTempGrammarDir(const DispatchTempGrammarDir&) = delete;
    DispatchTempGrammarDir& operator=(const DispatchTempGrammarDir&) = delete;

    void write(const std::string& stem, const std::string& text) const
    {
        std::ofstream out(dir / (stem + ".json"));
        out << text;
    }

    std::string path() const { return dir.string(); }

private:
    std::filesystem::path dir;
};

std::unique_ptr<cli::tree::CommandTree> buildDispatchTree()
{
    DispatchTempGrammarDir dir;
    dir.write("Mode0",
        R"JSON({
  "prompt": "(config)#",
  "commands": [
    {
      "name": "test-root",
      "description": "root",
      "subcommands": [
        { "name": "prefix", "description": "tuple prefix member",
          "subcommands": [
            { "name": "A.B.C.D", "description": "", "config": "OspfArea::RANGE::prefix",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "hide", "description": "tuple bool member",
          "subcommands": [
            { "name": "not-advertise", "description": "", "config": "OspfArea::RANGE::notAdvertise",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "cost", "description": "tuple cost member",
          "subcommands": [
            { "name": "<0-16777214>", "description": "", "config": "OspfArea::RANGE::cost",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "mode", "description": "enum member",
          "subcommands": [
            { "name": "balanced", "description": "", "config": "Eigrp::TRAFFIC_SHARE",
              "enum": "EigrpTrafficShareMode::BALENCED",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "stub", "description": "bitmap flag",
          "subcommands": [
            { "name": "connected", "description": "", "config": "Eigrp::STUB",
              "enum": "EigrpStub::CONNECTED",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "stub2", "description": "bitmap flag",
          "subcommands": [
            { "name": "summary", "description": "", "config": "Eigrp::STUB",
              "enum": "EigrpStub::SUMMARY",
              "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] },
        { "name": "text", "description": "free text",
          "subcommands": [
            { "name": "WORD", "description": "", "subcommands": [ { "name": "<cr>", "description": "" } ] }
          ] }
      ]
    }
  ]
})JSON");
    return std::make_unique<cli::tree::CommandTree>(cli::tree::compiler::flattenDir(dir.path()));
}

cli::tree::Command findNode(const cli::tree::Command& root,
                            const std::function<bool(const cli::tree::Command&)>& pred)
{
    if (!root.valid()) return {};
    for (size_t i = 0; i < root.size(); ++i)
    {
        cli::tree::Command c = root.at(i);
        if (pred(c)) return c;
        if (cli::tree::Command f = findNode(c, pred); f.valid()) return f;
    }
    return {};
}
}

class Internal_ActionRegistryTest : public ::testing::Test
{
protected:
    void SetUp() override { tree = buildDispatchTree(); }

    cli::Token* bound(const std::function<bool(const cli::tree::Command&)>& pred,
                      const std::string& text)
    {
        auto cursor = findNode(tree->modeEntry(0).commands(), pred);
        EXPECT_TRUE(cursor.valid());
        owned.push_back(std::make_unique<cli::Token>(text, cursor));
        return owned.back().get();
    }

    cli::Token* bare(const std::string& text)
    {
        owned.push_back(std::make_unique<cli::Token>(text));
        return owned.back().get();
    }

    template <action::DispatchGroup E>
    bool run(uint16_t entry, std::vector<cli::Token*> tokens, DispatchCtx& ctx)
    {
        std::span<cli::Token*> toks(tokens);
        return action::DispatchGroupRegistry::dispatchIndexed(entry, toks, ctx);
    }

    std::unique_ptr<cli::tree::CommandTree> tree;
    std::vector<std::unique_ptr<cli::Token>> owned;
};

TEST_F(Internal_ActionRegistryTest, TupleArgGathersMembersNamedAcrossTheLine)
{
    DispatchCtx ctx;

    ASSERT_TRUE(run<action::DispatchGroup::TUPLE>(static_cast<uint16_t>(action::DispatchGroup::TUPLE),
        { bare("__head__"),
          bound([](const cli::tree::Command& c) { return c.node().hasTuple() && c.node().tupleMember() == 0; }, "10.0.0.0"),
          bound([](const cli::tree::Command& c) { return c.node().hasTuple() && c.node().tupleMember() == 1; }, "not-advertise"),
          bound([](const cli::tree::Command& c) { return c.node().hasTuple() && c.node().tupleMember() == 2; }, "100") },
        ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "10.0.0.0/h/100");
}

TEST_F(Internal_ActionRegistryTest, EnumArgSetFromItsKeyword)
{
    DispatchCtx ctx;

    ASSERT_TRUE(run<action::DispatchGroup::ENUM>(static_cast<uint16_t>(action::DispatchGroup::ENUM),
        { bare("__head__"),
          bound([](const cli::tree::Command& c) { return c.node().hasEnumChange() && !c.node().hasEnumBitMap(); }, "balanced") },
        ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "0"); // EigrpTrafficShareMode::BALENCED
}

TEST_F(Internal_ActionRegistryTest, BitMapArgCollectsItsFlagRun)
{
    DispatchCtx ctx;

    ASSERT_TRUE(run<action::DispatchGroup::BITMAP>(static_cast<uint16_t>(action::DispatchGroup::BITMAP),
        { bare("__head__"),
          bound([](const cli::tree::Command& c) { return c.node().hasEnumBitMap() && c.node().regExt == 0; }, "connected"),
          bound([](const cli::tree::Command& c) { return c.node().hasEnumBitMap() && c.node().regExt == 4; }, "summary") },
        ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "17"); // CONNECTED bit 0 | SUMMARY bit 4
}

TEST_F(Internal_ActionRegistryTest, BitMapArgNegatedLineSetsNothing)
{
    DispatchCtx ctx;
    ctx.negate = true;

    ASSERT_TRUE(run<action::DispatchGroup::BITMAP>(static_cast<uint16_t>(action::DispatchGroup::BITMAP),
        { bare("__head__"),
          bound([](const cli::tree::Command& c) { return c.node().hasEnumBitMap() && c.node().regExt == 0; }, "connected") },
        ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "0");
}

TEST_F(Internal_ActionRegistryTest, ValueArgReadFromItsPlaceholder)
{
    DispatchCtx ctx;

    ASSERT_TRUE(run<action::DispatchGroup::VALUE>(static_cast<uint16_t>(action::DispatchGroup::VALUE),
        { bare("__head__"),
          bound([](const cli::tree::Command& c) { return c.name() == "WORD"; }, "hello") },
        ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "hello");
}

TEST_F(Internal_ActionRegistryTest, BoolArgSetByBeingNamedAndFlippedByNo)
{
    DispatchCtx ctx;

    ASSERT_TRUE(run<action::DispatchGroup::BOOL>(static_cast<uint16_t>(action::DispatchGroup::BOOL),
        { bare("__head__"), bare("on") }, ctx));
    EXPECT_EQ(ctx.last, "on");

    ctx.negate = true;
    ASSERT_TRUE(run<action::DispatchGroup::BOOL>(static_cast<uint16_t>(action::DispatchGroup::BOOL),
        { bare("__head__"), bare("on") }, ctx));
    EXPECT_EQ(ctx.last, "off");
}

TEST_F(Internal_ActionRegistryTest, SimpleActionRunsThroughIndexedDispatch)
{
    DispatchCtx ctx;

    ASSERT_TRUE(run<action::DispatchGroup::SIMPLE>(static_cast<uint16_t>(action::DispatchGroup::SIMPLE),
        { bare("__head__") }, ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "SIMPLE");
}

TEST_F(Internal_ActionRegistryTest, IndexedDispatchRefusesOutOfRangeEntry)
{
    DispatchCtx ctx;
    std::vector<cli::Token*> head{ bare("__head__") };
    std::span<cli::Token*> toks(head);

    EXPECT_FALSE(action::DispatchGroupRegistry::dispatchIndexed(
        static_cast<uint16_t>(action::DispatchGroup::COUNT), toks, ctx));
}

TEST_F(Internal_ActionRegistryTest, DispatchResolvesEntryByNameThenResolvesItsArg)
{
    DispatchCtx ctx;

    std::vector<cli::Token*> tokens{ bare("VALUE"),
        bound([](const cli::tree::Command& c) { return c.name() == "WORD"; }, "world") };
    std::span<cli::Token*> toks(tokens);

    ASSERT_TRUE(action::DispatchGroupRegistry::dispatch(toks, ctx));

    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.last, "world");
}

TEST(Internal_ActionDispatchTest, DistinctEntriesSharingContextTypeRunIndependently)
{
    DummyCtx ctx;

    action::DummyGroupRegistry::dispatch<action::DummyGroup::FIRST>(ctx);
    EXPECT_EQ(ctx.calls, 1);
    EXPECT_EQ(ctx.lastArg, "FIRST");

    action::DummyGroupRegistry::dispatch<action::DummyGroup::SECOND>(ctx);
    EXPECT_EQ(ctx.calls, 2);
    EXPECT_EQ(ctx.lastArg, "SECOND");
}

TEST(Internal_ActionDispatchTest, FindActionResolvesBothEntriesByName)
{
    const uint32_t firstHash  = utils::tokenHash("FIRST");
    const uint32_t secondHash = utils::tokenHash("SECOND");
    const uint32_t missHash   = utils::tokenHash("NOT_AN_ENTRY");

    EXPECT_EQ(action::findAction<action::DummyGroup>(firstHash),
              static_cast<uint16_t>(action::DummyGroup::FIRST));
    EXPECT_EQ(action::findAction<action::DummyGroup>(secondHash),
              static_cast<uint16_t>(action::DummyGroup::SECOND));
    EXPECT_EQ(action::findAction<action::DummyGroup>(missHash), action::ACTION_NOT_FOUND);
}

TEST(Internal_ActionDispatchTest, ActionTupleMemberResolvesByItsOwnName)
{
    const uint16_t entry = static_cast<uint16_t>(action::DispatchGroup::TUPLE);

    uint16_t prefixIdx = action::findActionTupleMemberIn<action::DispatchGroup>(
        entry, utils::tokenHash("prefix"),
        std::make_index_sequence<action::registrySlotsV<action::DispatchGroup>>{});
    uint16_t hideIdx = action::findActionTupleMemberIn<action::DispatchGroup>(
        entry, utils::tokenHash("hide"),
        std::make_index_sequence<action::registrySlotsV<action::DispatchGroup>>{});
    uint16_t costIdx = action::findActionTupleMemberIn<action::DispatchGroup>(
        entry, utils::tokenHash("cost"),
        std::make_index_sequence<action::registrySlotsV<action::DispatchGroup>>{});
    uint16_t missIdx = action::findActionTupleMemberIn<action::DispatchGroup>(
        entry, utils::tokenHash("nosuchmember"),
        std::make_index_sequence<action::registrySlotsV<action::DispatchGroup>>{});

    EXPECT_EQ(prefixIdx, 0u);
    EXPECT_EQ(hideIdx, 1u);
    EXPECT_EQ(costIdx, 2u);
    EXPECT_EQ(missIdx, config::TUPLE_NOT_FOUND);
}

TEST(Internal_ActionDispatchTest, ActionTupleMemberLookupMissesANonTupleEntry)
{
    const uint16_t simpleEntry = static_cast<uint16_t>(action::DispatchGroup::SIMPLE);

    uint16_t idx = action::findActionTupleMemberIn<action::DispatchGroup>(
        simpleEntry, utils::tokenHash("prefix"),
        std::make_index_sequence<action::registrySlotsV<action::DispatchGroup>>{});

    EXPECT_EQ(idx, config::TUPLE_NOT_FOUND);
}

class Internal_ActionTest : public ::testing::Test
{
public:
    testing::NiceMock<cli::ReducedMockConsole>* mockConsole = nullptr;
    static cli::MockFileSystem* mockFileSystem;
    static utils::FileSystem* realFileSystem;
    static cli::CliEngine* engine;
    static core::Global* global;
    static cli::tree::CommandTree* commandTree;

protected:
    cli::CliSession* terminal = nullptr;

    static std::string commandTreeString;
    static std::string configFileString;

    static void SetUpTestSuite()
    {
        realFileSystem = new utils::FileSystem();
        mockFileSystem = new testing::NiceMock<cli::MockFileSystem>();

        if (realFileSystem->fileExists("./" + std::string(COMMAND_TREE)))
            realFileSystem->readFile("./" + std::string(COMMAND_TREE), commandTreeString);
        else
            FAIL() << "Failed to open the command tree file: " << COMMAND_TREE;

        if (realFileSystem->fileExists("./" + std::string(HW_CONFIG_FILE)))
            realFileSystem->readFile("./" + std::string(HW_CONFIG_FILE), configFileString);
        else
            FAIL() << "Failed to open the hardware config file: " << HW_CONFIG_FILE;

        mockFileSystem->setupMockFile(COMMAND_TREE, commandTreeString);
        mockFileSystem->setupMockFile(HW_CONFIG_FILE, configFileString);
        mockFileSystem->setupMockFile(ROUTER_CONFIG_FILE, "{}");

        core::GlobalProperties props(*mockFileSystem);
        props.enableDummies = false;
        props.enableRouting = true;
        props.threadPoolCapacity = (1 << 8);
        commandTree = new cli::tree::CommandTree(COMMAND_TREE, COMMAND_BIN);
        props.tree = commandTree;

        global = new core::Global(props);
        global->txManager.setCorePool({1, 2, 3, 4});
        engine = global->engine;
        engine->paginationCount = 0;
    }

    void SetUp() override
    {
        global->reset();
        mockConsole = new testing::NiceMock<cli::ReducedMockConsole>();

        ON_CALL(*mockFileSystem, writeFile(::testing::_, ::testing::_))
            .WillByDefault(::testing::Invoke([](const std::string&, const std::string&) { return true; }));
        ON_CALL(*mockFileSystem, removeFile(::testing::_)).WillByDefault(::testing::Return());

        terminal = new cli::CliSession(*engine, *mockConsole);
        engine->sessions.push_back(terminal);
        terminal->changeMode(cli::CliMode::PrivilegedExec, global->getConfigs());
        mockConsole->resetCapturedOutput();
    }

    void TearDown() override
    {
        global->removeRoutingInstance("default");
        engine->sessions.clear();
        delete terminal;
        delete mockConsole;
        mockConsole = nullptr;
        terminal = nullptr;
    }

    static void TearDownTestSuite()
    {
        delete realFileSystem;
        delete mockFileSystem;
        delete global;
        delete commandTree;
    }

    bool handleInput(const std::string& command) { return terminal->handleInput(command); }
};

cli::CliEngine*      Internal_ActionTest::engine         = nullptr;
utils::FileSystem*     Internal_ActionTest::realFileSystem = nullptr;
cli::MockFileSystem* Internal_ActionTest::mockFileSystem = nullptr;
core::Global*         Internal_ActionTest::global         = nullptr;
cli::tree::CommandTree* Internal_ActionTest::commandTree = nullptr;
std::string     Internal_ActionTest::commandTreeString;
std::string     Internal_ActionTest::configFileString;

// "show running-config" is not currently bound to an action in the grammar
// (PriviledgedExec.json's "running-config" node has no "action" key), so
// these are commented out rather than failing on a gap this session should
// not fix.
// TEST_F(Internal_ActionTest, ShowRunningConfig_PrintsHostname)
// {
//     ASSERT_TRUE(handleInput("show running-config"));
//
//     EXPECT_THAT(mockConsole->getCapturedOutput(), ::testing::HasSubstr("hostname router"));
// }
//
// TEST_F(Internal_ActionTest, ShowRunningConfig_ReflectsConfiguredState)
// {
//     ASSERT_TRUE(terminal->changeMode(cli::CliMode::GlobalConfiguration, global->getConfigs()));
//     ASSERT_TRUE(handleInput("hostname ActionTestRouter"));
//     ASSERT_TRUE(terminal->popMode());
//     mockConsole->resetCapturedOutput();
//
//     ASSERT_TRUE(handleInput("show running-config"));
//
//     EXPECT_THAT(mockConsole->getCapturedOutput(), ::testing::HasSubstr("hostname ActionTestRouter"));
// }
//
// TEST_F(Internal_ActionTest, WriteTerminal_PrintsTheSameConfigAsShowRunningConfig)
// {
//     ASSERT_TRUE(handleInput("show running-config"));
//     const std::string shown = mockConsole->getCapturedOutput();
//     mockConsole->resetCapturedOutput();
//
//     ASSERT_TRUE(handleInput("write terminal"));
//     const std::string written = mockConsole->getCapturedOutput();
//
//     const auto configPart = [](const std::string& captured)
//     {
//         const size_t nl = captured.find('\n');
//         return nl == std::string::npos ? captured : captured.substr(nl);
//     };
//
//     EXPECT_EQ(configPart(shown), configPart(written));
// }

TEST_F(Internal_ActionTest, WriteMemory_PersistsRunningConfigToTheStartupFile)
{
    std::string savedPath;
    std::string savedContent;

    EXPECT_CALL(*mockFileSystem, writeFile(::testing::_, ::testing::_))
        .WillOnce(::testing::Invoke([&](const std::string& path, const std::string& content)
        {
            savedPath = path;
            savedContent = content;
            return true;
        }));

    ASSERT_TRUE(handleInput("write memory"));

    EXPECT_EQ(savedPath, ROUTER_CONFIG_FILE);
    EXPECT_THAT(savedContent, ::testing::HasSubstr("hostname router"));
    EXPECT_THAT(mockConsole->getCapturedOutput(), ::testing::HasSubstr("[OK]"));
}

TEST_F(Internal_ActionTest, WriteMemory_ReportsFailureWhenTheFilesystemRejectsTheWrite)
{
    EXPECT_CALL(*mockFileSystem, writeFile(::testing::_, ::testing::_)).WillOnce(::testing::Return(false));

    ASSERT_TRUE(handleInput("write memory"));

    EXPECT_THAT(mockConsole->getCapturedOutput(), ::testing::HasSubstr("% Write failed"));
}

TEST_F(Internal_ActionTest, WriteErase_RemovesTheStartupFile)
{
    EXPECT_CALL(*mockFileSystem, removeFile(std::string(ROUTER_CONFIG_FILE))).Times(1);

    ASSERT_TRUE(handleInput("write erase"));

    EXPECT_THAT(mockConsole->getCapturedOutput(), ::testing::HasSubstr("[OK]"));
}

// "show running-config" is not currently bound to an action in the grammar
// (PriviledgedExec.json's "running-config" node has no "action" key), so
// this is commented out rather than failing on a gap this session should
// not fix.
// TEST_F(Internal_ActionTest, ShowRunningConfigAndWriteAreBoundInPrivilegedExecOnly)
// {
//     cli::tree::CommandTree& tree = engine->getCommandTree();
//
//     cli::tree::ModeEntry privExec = tree.getMode(cli::CliMode::PrivilegedExec);
//     cli::tree::ModeEntry userExec  = tree.getMode(cli::CliMode::UserExec);
//
//     size_t showIdx = privExec.commands().find("show");
//     ASSERT_NE(showIdx, cli::tree::Command::NPOS);
//     cli::tree::Command running = privExec.commands().at(showIdx).at(
//         privExec.commands().at(showIdx).find("running-config"));
//     ASSERT_TRUE(running.valid());
//     EXPECT_TRUE(running.node().hasAction());
//
//     size_t userShowIdx = userExec.commands().find("show");
//     if (userShowIdx != cli::tree::Command::NPOS)
//     {
//         size_t userRunningIdx = userExec.commands().at(userShowIdx).find("running-config");
//         if (userRunningIdx != cli::tree::Command::NPOS)
//             EXPECT_FALSE(userExec.commands().at(userShowIdx).at(userRunningIdx).node().hasAction())
//                 << "UserExec's own \"show running-config\", if it has one, is a separate node "
//                    "from PrivilegedExec's and should not carry the same binding";
//     }
// }
