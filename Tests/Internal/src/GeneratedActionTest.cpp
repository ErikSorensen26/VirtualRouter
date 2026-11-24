class Internal_GeneratedActionTest;

#include <gtest/gtest.h>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <cli/modes/Mode.hpp>
#include <command/tree/CommandTree.h>
#include <command/tree/nodes/Command.h>
#include <core/Global.h>
#include <registry/config/global/GlobalRegistry.h>

#include <algorithm>
#include <string>

#include "mocks/MockConsole.hpp"
#include "mocks/MockFileSystem.hpp"

namespace
{
// One root-to-leaf path ending in a node with an action binding.
struct GeneratedActionLine
{
    std::string text;
};

// A word a person could type for @p placeholder: the low end of a range, a plain word, a documentation address.
std::string synthesizeArg(std::string_view placeholder, cli::Pattern pattern)
{
    switch (pattern)
    {
        case cli::P_WORD:    return "WORDVAL";
        case cli::P_LINE:    return "some free text";
        case cli::P_IPV4:    return "10.0.0.1";
        case cli::P_IPV6:    return "2001:db8::1";
        case cli::P_IPV6PFX: return "2001:db8::/32";
        case cli::P_IPV4PFX: return "10.0.0.0/24";
        case cli::P_NUMRNG:
        {
            const size_t dash = placeholder.find('-', 1);
            if (dash == std::string_view::npos) return std::string(placeholder);
            return std::string(placeholder.substr(1, dash - 1));
        }
        default:             return std::string(placeholder);
    }
}

// A decimal range such as <1.0-XX.YY> has no single word to type.
bool unsynthesizable(std::string_view placeholder, cli::Pattern pattern)
{
    return pattern == cli::P_NUMRNG && placeholder.substr(0, placeholder.find('-', 1)).find('.') != std::string_view::npos;
}

/**
 * Walks every root-to-<cr> path under `node`, keeping the ones that pass
 * through a hasAction() node -- mirroring collectPaths' shape in
 * GeneratedCommandTest.cpp, but emitting on "the line names an action" rather
 * than "the line binds config or moves a mode".
 */
void collectActionPaths(const cli::tree::Command& node, std::vector<std::string>& words,
                        std::vector<GeneratedActionLine>& out, bool sawAction, size_t depth)
{
    static constexpr size_t MAX_DEPTH    = 12;
    static constexpr size_t MAX_CHILDREN = 256;
    static constexpr size_t MAX_LINES    = 2000;

    if (depth > MAX_DEPTH || out.size() >= MAX_LINES) return;

    const size_t n = std::min(node.size(), MAX_CHILDREN);

    for (size_t i = 0; i < n; ++i)
    {
        cli::tree::Command child = node.at(i);
        if (!child.valid()) continue;

        const std::string_view name = child.name();

        if (name == "<cr>")
        {
            if (words.empty() || !sawAction) continue;

            std::string text;
            for (const std::string& w : words)
            {
                if (!text.empty()) text += ' ';
                text += w;
            }
            out.push_back({std::move(text)});
            continue;
        }

        const cli::Pattern pattern = cli::matchVolatilePattern(name);
        if (unsynthesizable(name, pattern)) continue;

        words.push_back(synthesizeArg(name, pattern));
        collectActionPaths(child, words, out, sawAction || child.node().hasAction(), depth + 1);
        words.pop_back();
    }
}

// Counts every hasAction() node reachable in `node`'s subtree, direct or not.
size_t countActionNodes(const cli::tree::Command& node, size_t depth = 0)
{
    static constexpr size_t MAX_DEPTH    = 12;
    static constexpr size_t MAX_CHILDREN = 256; // see collectActionPaths' doc on why not 24

    if (depth > MAX_DEPTH) return 0;

    size_t count = 0;
    const size_t n = std::min(node.size(), MAX_CHILDREN);
    for (size_t i = 0; i < n; ++i)
    {
        cli::tree::Command child = node.at(i);
        if (!child.valid()) continue;

        if (child.node().hasAction()) ++count;
        count += countActionNodes(child, depth + 1);
    }
    return count;
}
}

// FIXTURE

class Internal_GeneratedActionTest : public ::testing::Test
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
            .WillByDefault(::testing::Return(true));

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

    void resetContextFlags() { terminal->context.negate = false; terminal->context.defaulted = false; }
    cli::CliMode currentMode() { return terminal->getMode(); }

    // Every root-to-<cr> path through an action-bound node, across every mode.
    std::vector<GeneratedActionLine> generateAll()
    {
        cli::tree::CommandTree& tree = engine->getCommandTree();
        std::vector<GeneratedActionLine> all;

        for (size_t m = 0; m < static_cast<size_t>(cli::CliMode::Count); ++m)
        {
            const cli::CliMode mode = static_cast<cli::CliMode>(m);
            if (mode == cli::CliMode::None) continue;

            cli::tree::ModeEntry entry;
            try
            {
                entry = tree.getMode(mode);
            }
            catch (const std::exception&)
            {
                continue;
            }

            std::vector<std::string> words;
            collectActionPaths(entry.commands(), words, all, false, 0);
        }

        return all;
    }
};

cli::CliEngine*      Internal_GeneratedActionTest::engine         = nullptr;
utils::FileSystem*     Internal_GeneratedActionTest::realFileSystem = nullptr;
cli::MockFileSystem* Internal_GeneratedActionTest::mockFileSystem = nullptr;
core::Global*         Internal_GeneratedActionTest::global         = nullptr;
cli::tree::CommandTree* Internal_GeneratedActionTest::commandTree = nullptr;
std::string     Internal_GeneratedActionTest::commandTreeString;
std::string     Internal_GeneratedActionTest::configFileString;

TEST_F(Internal_GeneratedActionTest, GrammarBindsAtLeastOneAction)
{
    cli::tree::CommandTree& tree = engine->getCommandTree();
    cli::tree::ModeEntry entry = tree.getMode(cli::CliMode::PrivilegedExec);

    EXPECT_GT(countActionNodes(entry.commands()), 0u);
}

TEST_F(Internal_GeneratedActionTest, EveryGeneratedActionLineParsesAndRuns)
{
    const auto lines = generateAll();

    ASSERT_GT(lines.size(), 0u) << "the walk found no action-bound lines to check";

    std::vector<std::string> failures;

    for (const GeneratedActionLine& line : lines)
    {
        resetContextFlags();

        if (!handleInput(line.text) && failures.size() < 40)
            failures.push_back(line.text);
    }

    EXPECT_TRUE(failures.empty())
        << failures.size() << " generated action lines did not run, first few:\n"
        << [&] {
               std::string s;
               for (const std::string& f : failures) s += "  " + f + "\n";
               return s;
           }();
}

TEST_F(Internal_GeneratedActionTest, ActionLinesNeverChangeTheSessionMode)
{
    const auto lines = generateAll();
    ASSERT_GT(lines.size(), 0u);

    for (const GeneratedActionLine& line : lines)
    {
        const cli::CliMode before = currentMode();
        if (!handleInput(line.text)) continue;
        EXPECT_EQ(currentMode(), before) << "after: " << line.text;
    }
}
