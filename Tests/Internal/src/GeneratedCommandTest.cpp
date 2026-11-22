// GeneratedCommandTest.hpp

class Internal_GeneratedCommandTest;

#include <gtest/gtest.h>
#include <cctype>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <cli/session/CliUtils.h>
#include <cli/session/ConfigLoader.h>
#include <core/StartupFiles.hpp>
#include <cli/session/Token.hpp>
#include <cli/modes/Mode.hpp>
#include <command/tree/CommandTree.h>
#include <command/tree/nodes/Command.h>
#include <command/tree/nodes/ModeEntry.h>
#include <core/Global.h>
#include <registry/config/ConfigFieldResolver.hpp>
#include <registry/serializer/ConfigSerializer.hpp>
#include <registry/serializer/ConfigWriter.hpp>
#include <registry/serializer/RunningConfig.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "mocks/MockConsole.hpp"
#include "mocks/MockFileSystem.hpp"

namespace
{

// ARGUMENT SYNTHESIS

std::string synthesizeArg(std::string_view placeholder, cli::Pattern pattern, bool asMask = false)
{
    switch (pattern)
    {
        case cli::P_WORD:     return "WORDVAL";
        case cli::P_LINE:     return "some free text";
        case cli::P_HEX:      return "0x01020304";
        case cli::P_IPV4:     return asMask ? "255.255.255.0" : "10.0.0.1";
        case cli::P_IPV6:     return "2001:db8::1";
        case cli::P_IPV6PFX:  return "2001:db8::/32";
        case cli::P_IPV4PFX:  return "10.0.0.0/24";
        case cli::P_MAC:      return "0011.2233.4455";
        case cli::P_NUMRNG:
        {
            const size_t dash = placeholder.find('-', 1);
            if (dash == std::string_view::npos) return std::string(placeholder);

            std::string_view lo = placeholder.substr(1, dash - 1);
            if (lo.find('.') != std::string_view::npos) return std::string(placeholder);

            return std::string(lo);
        }
        default:
            return std::string(placeholder);
    }
}

bool isIPv4Mask(const cli::tree::Command& node, std::string_view name)
{
    return name == "A.B.C.D" && node.name() == "A.B.C.D";
}

bool isUnsupportedInterfaceType(std::string_view name)
{
    static constexpr std::string_view kept[] = { "Ethernet", "FastEthernet", "GigabitEthernet" };
    static constexpr std::string_view named[] = {
        "Loopback", "Tunnel", "Vlan", "Null", "Port-channel",
        "Virtual-Template", "NVI", "pseudowire",
    };
    for (std::string_view k : kept)
        if (name == k) return false;
    for (std::string_view n : named)
        if (name == n) return true;
    return false;
}

// True when @p modeName is the mode of an interface type isUnsupportedInterfaceType keeps out of the generated lines
// ("(config-if)#/Portchannel" for "Port-channel"), so no line enters it and none of its commands can be isolated.
bool isUnsupportedInterfaceMode(std::string_view modeName)
{
    static constexpr std::string_view named[] = {
        "loopback", "tunnel", "vlan", "null", "portchannel", "virtualtemplate", "nvi", "pseudowire",
    };
    std::string sub;
    if (const size_t slash = modeName.find('/'); slash != std::string_view::npos)
        for (const char c : modeName.substr(slash + 1))
            if (c != '-') sub += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (std::string_view n : named)
        if (sub == n) return true;
    return false;
}

bool isUnsynthesizable(std::string_view name, cli::Pattern pattern)
{
    if (pattern == cli::P_NUMRNG)
    {
        // A dotted-notation range; see synthesizeArg.
        const size_t dash = name.find('-', 1);
        return dash == std::string_view::npos
            || name.substr(1, dash - 1).find('.') != std::string_view::npos;
    }

    if (pattern != cli::P_NONE) return false;

    if (name.find(' ') != std::string_view::npos) return true;
    if (name.find('/') != std::string_view::npos) return true;

    const bool hasUpper = std::any_of(name.begin(), name.end(),
                                      [](char c) { return c >= 'A' && c <= 'Z'; });
    const bool hasSep = name.find('.') != std::string_view::npos
                     || name.find(':') != std::string_view::npos;

    return hasUpper && hasSep;
}

// PATH ENUMERATION

struct GeneratedLine
{
    std::string text;

    bool bindsConfig = false;
    bool movesMode = false;
    bool entersMode = false;
    bool needsNegate = false;

    int16_t entersModeTarget = -1;
};

void collectPaths(const cli::tree::Command& node, std::vector<std::string>& words,
                  std::vector<GeneratedLine>& out,
                  bool boundConfig, bool movedMode, bool enteredMode,
                  int16_t modeTarget, bool negateOnly, size_t depth)
{
    static constexpr size_t MAX_DEPTH    = 12;
    static constexpr size_t MAX_CHILDREN = 512;
    static constexpr size_t MAX_LINES    = 20000;

    if (depth > MAX_DEPTH || out.size() >= MAX_LINES) return;

    const size_t n = std::min(node.size(), MAX_CHILDREN);

    for (size_t i = 0; i < n; ++i)
    {
        cli::tree::Command child = node.at(i);
        if (!child.valid()) continue;

        const std::string_view name = child.name();

        if (name == "<cr>")
        {
            if (words.empty()) continue;

            if (!boundConfig && !movedMode) continue;

            std::string text = negateOnly ? "no" : "";
            for (const std::string& w : words)
            {
                if (!text.empty()) text += ' ';
                text += w;
            }
            out.push_back({std::move(text), boundConfig, movedMode, enteredMode,
                           negateOnly, modeTarget});
            continue;
        }

        if (isUnsupportedInterfaceType(name)) continue;

        const cli::tree::CommandNode& raw = child.node();

        if (!raw.isSupported() && !raw.isPartiallySupported())
            continue;

        const cli::Pattern pattern = cli::matchVolatilePattern(name);
        if (isUnsynthesizable(name, pattern)) continue;

        words.push_back(synthesizeArg(name, pattern, isIPv4Mask(node, name)));
        const int16_t childTarget = raw.hasModeChange()
            ? static_cast<int16_t>(raw.regExt)
            : modeTarget;

        // A deferred traversal binds a container to rescope into, not a value to write: it is how a show holds its VRF
        // until the line says whether it means every one, so it makes no line a config line.
        const bool deferredRescope = raw.hasConfig() && raw.hasDeferred()
            && config::resolveScopeAt(config::RegistryEntries{}, raw.fieldRegistryId(),
                                      static_cast<uint16_t>(raw.enumIndex())).isContainer;
        collectPaths(child, words, out,
                     boundConfig || (raw.hasConfig() && !deferredRescope),
                     movedMode || raw.hasModeChange(),
                     enteredMode || raw.hasModeChange(),
                     childTarget,
                     negateOnly || child.hasProp(cli::tree::CommandNode::NEGATE_SHOW),
                     depth + 1);
        words.pop_back();
    }
}

// REGISTRY SNAPSHOTTING

inline void mixInto(uint64_t& h, uint64_t v)
{
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
}

template <typename ENUM>
uint64_t hashRegistry(void* ptr)
{
    if (!ptr) return 0;

    uint64_t h = 0xcbf29ce484222325ull;
    auto& reg = *static_cast<ENUM*>(ptr);

    for (size_t i = 0; i < config::registrySlotsV<ENUM>; ++i)
    {
        reg.visit(i, [&](auto&& accessor)
        {
            using A = std::remove_cvref_t<decltype(accessor)>;

            mixInto(h, i);

            if constexpr (requires { typename A::key; accessor.get().size(); })
            {
                mixInto(h, accessor.get().size());

                uint64_t members = 0;
                for (const auto& [k, v] : accessor.get())
                {
                    (void)k;
                    members += reinterpret_cast<uintptr_t>(v);
                }
                mixInto(h, members);
            }
            // A list field, read under its own lock.
            else if constexpr (requires { accessor.readEach([](auto&){}); })
            {
                mixInto(h, accessor.size());
            }
            // A scalar that may be unset; hasValue is itself state.
            else if constexpr (requires { accessor.hasValue(); accessor.load(); })
            {
                mixInto(h, accessor.hasValue() ? 1 : 0);
                if (accessor.hasValue())
                {
                    auto v = accessor.load();
                    using V = std::remove_cvref_t<decltype(v)>;

                    if constexpr (std::is_convertible_v<V, std::string_view>)
                    {
                        const std::string_view sv{v};
                        mixInto(h, sv.size());
                        for (char c : sv) mixInto(h, static_cast<unsigned char>(c));
                    }
                    else if constexpr (requires { static_cast<uint64_t>(v); })
                    {
                        mixInto(h, static_cast<uint64_t>(v));
                    }
                    else
                    {
                        const auto* bytes = reinterpret_cast<const unsigned char*>(&v);
                        for (size_t b = 0; b < sizeof(v); ++b) mixInto(h, bytes[b]);
                    }
                }
            }
            else if constexpr (requires { accessor.overridden(); accessor.load(); })
            {
                mixInto(h, accessor.overridden() ? 1 : 0);
                {
                    auto v = accessor.load();
                    using V = std::remove_cvref_t<decltype(v)>;

                    if constexpr (std::is_convertible_v<V, std::string_view>)
                    {
                        const std::string_view sv{v};
                        mixInto(h, sv.size());
                        for (char c : sv) mixInto(h, static_cast<unsigned char>(c));
                    }
                    else if constexpr (requires { static_cast<uint64_t>(v); })
                    {
                        mixInto(h, static_cast<uint64_t>(v));
                    }
                    else
                    {
                        const auto* bytes = reinterpret_cast<const unsigned char*>(&v);
                        for (size_t b = 0; b < sizeof(v); ++b) mixInto(h, bytes[b]);
                    }
                }
            }
            else if constexpr (requires { static_cast<uint64_t>(accessor.load()); })
            {
                mixInto(h, static_cast<uint64_t>(accessor.load()));
            }
            else if constexpr (requires { accessor.load(); })
            {
                auto v = accessor.load();
                using V = std::remove_cvref_t<decltype(v)>;

                if constexpr (std::is_convertible_v<V, std::string_view>)
                {
                    const std::string_view sv{v};
                    mixInto(h, sv.size());
                    for (char c : sv) mixInto(h, static_cast<unsigned char>(c));
                }
                else
                {
                    const auto* bytes = reinterpret_cast<const unsigned char*>(&v);
                    for (size_t b = 0; b < sizeof(v); ++b) mixInto(h, bytes[b]);
                }
            }
        });
    }

    return h;
}

// Dispatches hashRegistry on a registry id known only at runtime.
uint64_t hashContext(const cli::Context& ctx)
{
    if (ctx.ctxRegistry == cli::Context::NO_REGISTRY) return 0;

    uint64_t h = 0;
    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        using ENUM = typename Entry::type;
        if constexpr (config::hasFieldsV<ENUM>)
            if (config::registryIdV<ENUM> == ctx.ctxRegistry)
                h = hashRegistry<ENUM>(ctx.ctx);
    });

    return h;
}

}

// FIXTURE

class Internal_GeneratedCommandTest : public ::testing::Test
{
private:
    static core::Global* global;
public:
    testing::NiceMock<cli::ReducedMockConsole>* mockConsole = nullptr;
    static cli::MockFileSystem* mockFileSystem;
    static utils::FileSystem* realFileSystem;
    static cli::CliEngine* engine;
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

        terminal = new cli::CliSession(*engine, *mockConsole);
        engine->sessions.push_back(terminal);
        terminal->changeMode(cli::CliMode::PrivilegedExec, global->getConfigs());
        terminal->changeMode(cli::CliMode::GlobalConfiguration, global->getConfigs());
        mockConsole->resetCapturedOutput();
    }

    void TearDown() override
    {
        // Dropped before the session, which may still point into one of them.
        scratchRegistries.clear();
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

public:
    bool handleInput(const std::string& command) { return terminal->handleInput(command + "\n"); }

    bool nudgeOff(const std::string& lineText)
    {
        if (handleInput("no " + lineText)) return true;

        std::istringstream words(lineText);
        std::vector<std::string> parts{std::istream_iterator<std::string>(words),
                                        std::istream_iterator<std::string>()};

        for (size_t n = parts.size(); n-- > 1; )
        {
            std::string prefix = "no";
            for (size_t i = 0; i < n; ++i) prefix += " " + parts[i];
            if (handleInput(prefix)) return true;
        }

        return false;
    }

    bool parsesOk(std::string cmd)
    {
        terminal->context.negate    = false;
        terminal->context.defaulted = false;

        return terminal->parseInput(cmd).status == cli::CliSession::ParseResult::Status::OK_;
    }

    const char* parseStatusName(std::string cmd)
    {
        terminal->context.negate    = false;
        terminal->context.defaulted = false;

        using S = cli::CliSession::ParseResult::Status;
        switch (terminal->parseInput(cmd).status)
        {
            case S::EMPTY:      return "EMPTY";
            case S::OK_:        return "OK";
            case S::HELP:       return "HELP";
            case S::TAB:        return "TAB";
            case S::INVALID:    return "INVALID";
            case S::AMBIGUOUS:  return "AMBIGUOUS";
            case S::INCOMPLETE: return "INCOMPLETE";
            case S::GLOBAL_CMD: return "GLOBAL_CMD";
            case S::DO_COMMAND: return "DO_COMMAND";
        }
        return "?";
    }

    const cli::Context& sessionContext() const { return terminal->context; }
    cli::CliMode currentMode() { return terminal->getMode(); }

    struct ModeLines
    {
        cli::CliMode mode = cli::CliMode::None;
        std::string modeName;
        uint16_t registryId = cli::tree::ModeEntryNode::REGISTRY_NONE;
        std::vector<GeneratedLine> lines;
    };

    std::vector<ModeLines> generateAll()
    {
        cli::tree::CommandTree& tree = engine->getCommandTree();
        std::vector<ModeLines> all;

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
                // A cli::CliMode the shipped grammar declares no command list for.
                continue;
            }

            ModeLines ml;
            ml.mode = mode;
            ml.registryId = entry.hasRegistry()
                ? entry.registryId()
                : cli::tree::ModeEntryNode::REGISTRY_NONE;

            ml.modeName = std::string(entry.name());
            if (!entry.subName().empty())
                ml.modeName += "/" + std::string(entry.subName());

            std::vector<std::string> words;
            collectPaths(entry.commands(), words, ml.lines,
                         false, false, false, -1, false, 0);

            all.push_back(std::move(ml));
        }

        return all;
    }

    static bool subtreeContainsLine(cli::CliMode mode, const GeneratedLine* target,
                                    const std::map<cli::CliMode, const ModeLines*>& byMode,
                                    std::set<cli::CliMode>& inStack)
    {
        const auto it = byMode.find(mode);
        if (it == byMode.end()) return false;

        for (const GeneratedLine& line : it->second->lines)
            if (&line == target) return true;

        if (!inStack.insert(mode).second) return false; // cycle guard

        bool found = false;
        for (const GeneratedLine& line : it->second->lines)
        {
            if (!line.entersMode) continue;
            if (subtreeContainsLine(static_cast<cli::CliMode>(line.entersModeTarget),
                                    target, byMode, inStack))
            {
                found = true;
                break;
            }
        }

        inStack.erase(mode);
        return found;
    }

    static void emitModeBody(std::ostringstream& ss, const ModeLines& ml,
                             const std::map<cli::CliMode, const ModeLines*>& byMode,
                             std::set<cli::CliMode>& inStack, const std::string& indent,
                             const GeneratedLine* only)
    {
        for (const GeneratedLine& line : ml.lines)
        {
            if (line.entersMode || line.movesMode) continue;
            if (only && &line != only) continue;
            ss << indent << line.text << '\n';
        }

        std::set<cli::CliMode> entered;

        for (const GeneratedLine& line : ml.lines)
        {
            if (!line.entersMode) continue;

            const cli::CliMode target = static_cast<cli::CliMode>(line.entersModeTarget);
            if (entered.count(target)) continue;
            if (!inStack.insert(target).second) continue; // cycle guard

            const auto it = byMode.find(target);
            if (it != byMode.end())
            {
                if (only)
                {
                    std::set<cli::CliMode> probe;
                    if (!subtreeContainsLine(target, only, byMode, probe))
                    {
                        inStack.erase(target);
                        continue;
                    }
                }

                ss << indent << line.text << '\n';
                emitModeBody(ss, *it->second, byMode, inStack, indent + " ", only);
                entered.insert(target);
            }

            inStack.erase(target);
        }
    }

    static std::string buildIsolatedConfigText(const std::vector<ModeLines>& all,
                                               const GeneratedLine& target)
    {
        std::map<cli::CliMode, const ModeLines*> byMode;
        for (const ModeLines& ml : all) byMode[ml.mode] = &ml;

        const auto it = byMode.find(cli::CliMode::GlobalConfiguration);
        if (it == byMode.end()) return {};

        std::ostringstream ss;
        std::set<cli::CliMode> inStack{cli::CliMode::GlobalConfiguration};
        emitModeBody(ss, *it->second, byMode, inStack, "", &target);
        return ss.str();
    }

    bool standIn(const ModeLines& ml)
    {
        while (currentMode() != cli::CliMode::GlobalConfiguration && terminal->popMode()) {}

        if (ml.registryId == cli::tree::ModeEntryNode::REGISTRY_NONE)
            return ml.mode == cli::CliMode::GlobalConfiguration
                && terminal->changeMode(cli::CliMode::GlobalConfiguration, global->getConfigs());

        if (ml.mode == cli::CliMode::GlobalConfiguration)
            return terminal->changeMode(cli::CliMode::GlobalConfiguration, global->getConfigs());

        bool ok = false;
        config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
        {
            using ENUM = typename Entry::type;
            if constexpr (config::hasFieldsV<ENUM>)
            {
                using Reg = ENUM;
                if (config::registryIdV<ENUM> != ml.registryId || ok) return;

                if constexpr (std::is_default_constructible_v<Reg>)
                {
                    auto owned = std::make_unique<Reg>();
                    Reg& reg = *owned;
                    scratchRegistries.push_back(
                        std::shared_ptr<void>(owned.release(),
                                              [](void* p) { delete static_cast<Reg*>(p); }));
                    ok = terminal->changeMode(ml.mode, reg);
                }
            }
        });

        return ok;
    }

    void clearScratch() { scratchRegistries.clear(); }

    void resetRouter()
    {
        scratchRegistries.clear();
        global->removeRoutingInstance("default");
        engine->sessions.clear();
        delete terminal;
        terminal = nullptr;

        global->reset();

        terminal = new cli::CliSession(*engine, *mockConsole);
        engine->sessions.push_back(terminal);
        terminal->changeMode(cli::CliMode::PrivilegedExec, global->getConfigs());
        terminal->changeMode(cli::CliMode::GlobalConfiguration, global->getConfigs());
        mockConsole->resetCapturedOutput();
    }

    void resetIsolated()
    {
        isolatedSession.reset();
        isolatedConsole.reset();
        isolatedConfigs = std::make_unique<config::GlobalRegistry>();

        isolatedConsole = std::make_unique<testing::NiceMock<cli::ReducedMockConsole>>();
        isolatedSession = std::make_unique<cli::CliSession>(*engine, *isolatedConsole);
        isolatedSession->changeMode(cli::CliMode::PrivilegedExec, *isolatedConfigs);
        isolatedSession->changeMode(cli::CliMode::GlobalConfiguration, *isolatedConfigs);
    }

    bool isolatedHandleInput(const std::string& command)
    {
        return isolatedSession->handleInput(command + "\n");
    }

    config::GlobalRegistry& isolatedGlobalConfigs() { return *isolatedConfigs; }

private:
    std::vector<std::shared_ptr<void>> scratchRegistries;
    std::unique_ptr<config::GlobalRegistry> isolatedConfigs;
    std::unique_ptr<testing::NiceMock<cli::ReducedMockConsole>> isolatedConsole;
    std::unique_ptr<cli::CliSession> isolatedSession;
};

cli::CliEngine*      Internal_GeneratedCommandTest::engine         = nullptr;
utils::FileSystem*     Internal_GeneratedCommandTest::realFileSystem = nullptr;
cli::MockFileSystem* Internal_GeneratedCommandTest::mockFileSystem = nullptr;
core::Global*         Internal_GeneratedCommandTest::global         = nullptr;
cli::tree::CommandTree* Internal_GeneratedCommandTest::commandTree = nullptr;
std::string     Internal_GeneratedCommandTest::commandTreeString;
std::string     Internal_GeneratedCommandTest::configFileString;

// GENERATOR

TEST_F(Internal_GeneratedCommandTest, GeneratorProducesLinesForManyModes)
{
    const auto all = generateAll();

    size_t modesWithLines = 0;
    size_t total = 0;
    for (const auto& ml : all)
    {
        if (!ml.lines.empty()) ++modesWithLines;
        total += ml.lines.size();
    }

    EXPECT_GT(modesWithLines, 5u) << "the walk reached almost no modes";
    EXPECT_GT(total, 200u) << "the walk produced too few lines to mean anything";
}

TEST_F(Internal_GeneratedCommandTest, SynthesizedArgumentsMatchTheirPlaceholders)
{
    EXPECT_EQ(synthesizeArg("<1-65535>", cli::P_NUMRNG), "1");
    EXPECT_EQ(synthesizeArg("<0-4294967295>", cli::P_NUMRNG), "0");
    EXPECT_EQ(synthesizeArg("WORD", cli::P_WORD), "WORDVAL");
    EXPECT_EQ(synthesizeArg("A.B.C.D", cli::P_IPV4), "10.0.0.1");

    EXPECT_TRUE(isUnsynthesizable("<1.0-XX.YY>", cli::P_NUMRNG));
    EXPECT_FALSE(isUnsynthesizable("<1-65535>", cli::P_NUMRNG));
}

// GENERATED CHECKS

TEST_F(Internal_GeneratedCommandTest, ReportsWhichModesCanBeStoodIn)
{
    const auto all = generateAll();

    for (const auto& ml : all)
    {
        if (ml.lines.empty()) continue;

        const bool stood = standIn(ml);
        std::cout << (stood ? "  stand   " : "  CANNOT  ")
                  << ml.modeName
                  << "  registry=" << ml.registryId
                  << "  lines=" << ml.lines.size();

        if (stood) std::cout << "  landedIn=" << static_cast<int>(currentMode());

        std::cout << "\n";
    }

    SUCCEED();
}

TEST_F(Internal_GeneratedCommandTest, EveryGeneratedLineParses)
{
    const auto all = generateAll();

    size_t checked = 0;
    std::vector<std::string> failures;

    for (const auto& ml : all)
    {
        for (const GeneratedLine& line : ml.lines)
        {
            if (!standIn(ml)) break;

            if (!parsesOk(line.text) && failures.size() < 40)
                failures.push_back(ml.modeName + ": " + line.text
                                   + "  [" + parseStatusName(line.text) + "]");

            ++checked;
        }
    }

    EXPECT_GT(checked, 0u);

    EXPECT_TRUE(failures.empty())
        << failures.size() << " generated lines did not parse, first few:\n"
        << [&] {
               std::string s;
               for (const std::string& f : failures) s += "  " + f + "\n";
               return s;
           }();
}

TEST_F(Internal_GeneratedCommandTest, EveryBindingCommandChangesTheConfig)
{
    const auto all = generateAll();

    std::vector<std::string> silent;
    size_t checked = 0;

    for (const auto& ml : all)
    {
        for (const GeneratedLine& line : ml.lines)
        {
            if (!line.bindsConfig || line.movesMode) continue;
            if (line.needsNegate) continue;
            if (!standIn(ml)) break;
            nudgeOff(line.text);

            nudgeOff(line.text);

            const cli::Context& ctx = sessionContext();
            const uint64_t before = hashContext(ctx);

            const bool ran = handleInput(line.text);

            const uint64_t after = hashContext(ctx);
            ++checked;

            if (!ran) continue;

            if (before == after && silent.size() < 400)
                silent.push_back(ml.modeName + ": " + line.text);
        }
    }

    EXPECT_GT(checked, 0u) << "no binding lines were reachable to check";

    constexpr size_t KNOWN_INCOMPLETE_BINDINGS = 193;

    EXPECT_LE(silent.size(), KNOWN_INCOMPLETE_BINDINGS)
        << silent.size() << " commands bind a config field but wrote nothing "
        << "(known baseline is " << KNOWN_INCOMPLETE_BINDINGS << "):\n"
        << [&] {
               std::string s;
               for (const std::string& f : silent) s += "  " + f + "\n";
               return s;
           }();
}

TEST_F(Internal_GeneratedCommandTest, ModeChangesRoundTripBackToWhereTheyStarted)
{
    const auto all = generateAll();

    std::vector<std::string> stuck;
    size_t checked = 0;

    for (const auto& ml : all)
    {
        for (const GeneratedLine& line : ml.lines)
        {
            if (!line.entersMode) continue;

            if (!standIn(ml)) break;

            const cli::Context& ctx = sessionContext();
            void* const    homePtr = ctx.ctx;
            const uint16_t homeReg = ctx.ctxRegistry;

            if (!handleInput(line.text)) continue;
            ++checked;

            // Only lines that actually entered somewhere have a trip to make.
            if (currentMode() == ml.mode) continue;

            handleInput("exit");

            if ((ctx.ctx != homePtr || ctx.ctxRegistry != homeReg)
                && stuck.size() < 40)
            {
                stuck.push_back(ml.modeName + ": " + line.text);
            }
        }
    }

    EXPECT_GT(checked, 0u) << "no mode-changing lines were reachable to check";

    EXPECT_TRUE(stuck.empty())
        << stuck.size() << " mode changes did not return to their entry target:\n"
        << [&] {
               std::string s;
               for (const std::string& f : stuck) s += "  " + f + "\n";
               return s;
           }();
}

TEST_F(Internal_GeneratedCommandTest, EveryEnteredModeCarriesItsRegistryTag)
{
    const auto all = generateAll();

    std::vector<std::string> untagged;

    for (const auto& ml : all)
    {
        for (const GeneratedLine& line : ml.lines)
        {
            if (!line.entersMode) continue;

            if (!standIn(ml)) break;
            if (!handleInput(line.text)) continue;
            if (currentMode() == ml.mode) continue;

            const cli::Context& ctx = sessionContext();
            if (ctx.ctx != nullptr
                && ctx.ctxRegistry == cli::Context::NO_REGISTRY
                && untagged.size() < 40)
            {
                untagged.push_back(ml.modeName + ": " + line.text);
            }
        }
    }

    EXPECT_TRUE(untagged.empty())
        << untagged.size() << " modes were entered with an untagged context:\n"
        << [&] {
               std::string s;
               for (const std::string& f : untagged) s += "  " + f + "\n";
               return s;
           }();
}

TEST_F(Internal_GeneratedCommandTest, EveryCommandLoadsAndExportsInIsolation)
{
    const auto all = generateAll();

    auto normalize = [](const std::string& text)
    {
        std::set<std::string> out;
        std::istringstream lines(text);
        std::string line;
        while (std::getline(lines, line))
        {
            const size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            const std::string trimmed = line.substr(first);
            if (trimmed.empty()) continue;
            out.insert(trimmed);
        }
        return out;
    };

    size_t checked = 0;
    std::vector<std::string> refused;
    std::vector<std::string> lost;

    for (const auto& ml : all)
    {
        for (const GeneratedLine& line : ml.lines)
        {
            if (!line.bindsConfig || line.movesMode) continue;
            if (line.needsNegate) continue;

            const std::string configText = buildIsolatedConfigText(all, line);
            // A mode of an interface type the generator keeps out has no line that enters it; any other is a failure.
            if (configText.empty() && isUnsupportedInterfaceMode(ml.modeName)) continue;
            ASSERT_FALSE(configText.empty())
                << "could not reach " << ml.modeName << " to isolate: " << line.text;

            resetIsolated();

            bool anyRefused = false;
            {
                std::istringstream lines(configText);
                std::string text;
                while (std::getline(lines, text))
                {
                    const size_t first = text.find_first_not_of(" \t");
                    if (first == std::string::npos) continue;
                    std::string trimmed = text.substr(first);
                    if (trimmed.empty() || trimmed[0] == '!') continue;

                    if (!isolatedHandleInput(trimmed))
                    {
                        anyRefused = true;
                    }
                }
            }

            ++checked;

            if (anyRefused)
            {
                refused.push_back(ml.modeName + ": " + line.text);
                continue;
            }

            const std::string rendered =
                config::serializer::renderRunningConfig(engine->getCommandPathIndex(), isolatedGlobalConfigs());

            const std::set<std::string> roundTripped = normalize(rendered);
            if (!roundTripped.count(line.text))
            {
                std::cout << "---------BEFORE---------\n";
                std::cout << configText << "\n";
                std::cout << "---------AFTER----------\n";
                for (const auto& str : roundTripped)
                    std::cout << str << "\n";

                lost.push_back(ml.modeName + ": " + line.text);
            }
        }
    }

    EXPECT_GT(checked, 0u) << "no isolated commands were reachable to check";

    std::cout << "=== isolated command check: " << checked << " commands, "
              << refused.size() << " refused by the loader, "
              << lost.size() << " did not survive serialization ===\n";
    for (const std::string& c : refused) std::cout << "  X " << c << "\n";
    for (const std::string& c : lost)    std::cout << "  - " << c << "\n";

    EXPECT_TRUE(refused.empty())
        << refused.size() << " generated commands the config loader refused in isolation";
    EXPECT_TRUE(lost.empty())
        << lost.size() << " generated commands did not survive serialization in isolation";
}

