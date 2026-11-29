// ShowInterpreterTest.cpp

#include <gtest/gtest.h>
#include <command/Compiler.h>
#include <command/show/Formats.h>
#include <registry/show/interpret/Interpreter.h>
#include <registry/show/format/Legend.h>
#include <registry/show/format/LineBuilder.h>
#include <registry/show/format/Output.h>
#include <registry/show/format/Table.h>
#include <registry/show/output/Pager.h>
#include <types/IPAddress.h>
#include <utils/TokenHash.hpp>
#include <utils/debug/FormatPlaceholders.hpp>
#include <registry/show/output/Json.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <regex>
#include <unistd.h>

namespace
{
// `show version` as the grammar types it; its "show" node renders the format named "version".
constexpr const char* GRAMMAR = R"({ "prompt": "(config)#", "commands": [
    { "name": "show", "description": "", "subcommands": [
        { "name": "version", "description": "", "show": "version", "subcommands": [
            { "name": "hardware", "description": "", "subcommands": [
                { "name": "ports", "description": "", "subcommands": [
                    { "name": "brief", "description": "", "subcommands": [
                        { "name": "counters", "description": "", "subcommands": [
                            { "name": "errors", "description": "" },
                            { "name": "<cr>", "description": "" } ] },
                        { "name": "<cr>", "description": "" } ] },
                    { "name": "<cr>", "description": "" } ] },
                { "name": "<cr>", "description": "" } ] },
            { "name": "interface", "description": "", "subcommands": [
                { "name": "WORD", "description": "", "subcommands": [
                    { "name": "brief", "description": "" } ] } ] },
            { "name": "detail", "description": "" },
            { "name": "<cr>", "description": "" } ] } ] } ] })";

// A grammar and a show directory on disk, since both compilers read files.
class TempSources
{
public:
    TempSources()
    {
        static std::atomic<unsigned> counter{0};
        root = std::filesystem::temp_directory_path()
            / ("showinterp-test-" + std::to_string(::getpid()) + "-" + std::to_string(counter++));
        std::filesystem::create_directories(root / "grammar");
        std::filesystem::create_directories(root / "show");
        std::ofstream(root / "grammar" / "Mode0.json") << GRAMMAR;
    }

    ~TempSources()
    {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }

    TempSources(const TempSources&) = delete;
    TempSources& operator=(const TempSources&) = delete;

    void format(const std::string& name, const std::string& xml) const
    {
        const std::string tagged = std::regex_replace(xml, std::regex("<show\\s*(/?)>"),
            "<show name=\"" + name + "\"$1>", std::regex_constants::format_first_only);
        std::ofstream(root / "show" / (name + ".xml")) << tagged;
    }

    command::Image compile() const
    {
        return command::Image(command::Storage(command::compile({ (root / "grammar").string(), (root / "show").string() })));
    }

private:
    std::filesystem::path root;
};

// No props: these formats only exercise selection.
struct NoProps
{
    struct Root {};

    template <typename F>
    static bool visitProp(uint32_t, Root&, F&&) { return false; }

    static void scopeOf(uint32_t, std::vector<uint32_t>&) {}
};

// Compiles xml as the "version" format and renders it with typed as the words after `show version`.
std::string render(const std::string& xml, const std::vector<const char*>& typed = {})
{
    TempSources src;
    src.format("version", xml);
    command::Image image = src.compile();
    show::Formats formats(image);

    std::vector<uint32_t> words;
    for (const char* w : typed) words.push_back(utils::tokenHash(w));

    NoProps::Root root;
    show::ShowContext values = show::ShowContext::of<NoProps>(root);
    show::formatter::Builder out;
    show::Interpreter(out, values).render(show::Node(formats, *formats.find("version")), words);
    return out.finish().str();
}

std::string compileError(const std::string& name, const std::string& xml)
{
    try
    {
        TempSources src;
        src.format(name, xml);
        src.compile();
    }
    catch (const std::runtime_error& e)
    {
        return e.what();
    }
    return {};
}

bool has(const std::string& text, const char* piece)
{
    return text.find(piece) != std::string::npos;
}

constexpr const char* NESTED = R"(<show>
    <line>system</line>
    <section cmd="hardware">
        <title>Hardware</title>
        <line>summary</line>
        <line cmd="ports">port list</line>
    </section>
    <line cmd="detail">details</line>
</show>)";
}

class Internal_ShowInterpreterTest : public ::testing::Test {};

namespace
{
// A stat whose props take the value of the `@N` a format wrote.
struct CallStat : show::StatBase<CallStat>
{
    std::string echo(const std::string* text) const { return text ? *text : "none"; }                      // pointer: null when not typed
    std::string loud(const std::string& text) const { return text + "!"; }                                  // value: not called when not typed
    std::string twice(std::optional<uint32_t> n) const { return n ? std::to_string(*n * 2) : "unset"; }    // optional: not called when not typed
    std::string plain() const { return "plain"; }
};

bool call(show::ShowContext& ctx, std::string_view name, int index, std::string& text)
{
    show::Value v;
    const bool known = ctx.lookupCall(utils::tokenHash(name), index, v);
    text = v.text;
    return known;
}
}

TEST_F(Internal_ShowInterpreterTest, ACallNamesAPropAndTheValueItIsHanded)
{
    const show::Expression expr("echo(@1)");
    EXPECT_FALSE(expr.variable().has_value());                   // a call is not read in place
    EXPECT_EQ(expr.listName(), utils::tokenHash("echo"));        // its rows are found under the name

    const show::Expression plain("echo");
    EXPECT_EQ(plain.variable(), utils::tokenHash("echo"));
    EXPECT_EQ(plain.listName(), utils::tokenHash("echo"));
}

TEST_F(Internal_ShowInterpreterTest, ABadCallReadsNothing)
{
    CallStat stat;
    show::ShowContext ctx = show::ShowContext::ofStat(stat);
    for (const char* body : {"echo(@0)", "echo(5)", "echo(@)", "echo(@1", "echo(@1))x"})
        EXPECT_TRUE(show::Expression(body).evaluate(ctx).text.empty()) << body;
}

TEST_F(Internal_ShowInterpreterTest, APointerParameterThatWasNotTypedIsPassedNull)
{
    CallStat stat;
    const std::vector<std::string> typed{"hello"};
    std::string text;

    show::ShowContext none = show::ShowContext::ofStat(stat);
    EXPECT_TRUE(call(none, "echo", 1, text));
    EXPECT_EQ(text, "none");

    show::ShowContext given = show::ShowContext::ofStat(stat);
    given.setArguments(typed);
    EXPECT_TRUE(call(given, "echo", 1, text));
    EXPECT_EQ(text, "hello");

    show::ShowContext beyond = show::ShowContext::ofStat(stat);
    beyond.setArguments(typed);
    EXPECT_TRUE(call(beyond, "echo", 2, text)); // only one value was typed
    EXPECT_EQ(text, "none");
}

TEST_F(Internal_ShowInterpreterTest, AnyOtherParameterThatWasNotTypedSkipsTheCall)
{
    CallStat stat;
    const std::vector<std::string> typed{"hello", "7", "seven"};
    std::string text;

    show::ShowContext none = show::ShowContext::ofStat(stat);
    EXPECT_TRUE(call(none, "loud", 1, text));   // the prop is still known, it shows nothing
    EXPECT_TRUE(text.empty());
    EXPECT_TRUE(call(none, "twice", 1, text));
    EXPECT_TRUE(text.empty());

    show::ShowContext given = show::ShowContext::ofStat(stat);
    given.setArguments(typed);
    EXPECT_TRUE(call(given, "loud", 1, text));
    EXPECT_EQ(text, "hello!");
    EXPECT_TRUE(call(given, "twice", 2, text));
    EXPECT_EQ(text, "14");
    EXPECT_TRUE(call(given, "twice", 3, text)); // "seven" is not a number
    EXPECT_TRUE(text.empty());
}

TEST_F(Internal_ShowInterpreterTest, ACallReadsAgainWhatWasReadBeforeIt)
{
    CallStat stat;
    const std::vector<std::string> typed{"hello"};
    show::ShowContext ctx = show::ShowContext::ofStat(stat);
    ctx.setArguments(typed);

    show::Value v;
    ASSERT_TRUE(ctx.lookup(utils::tokenHash("echo"), v));
    EXPECT_EQ(v.text, "none");                    // read plain first

    std::string text;
    EXPECT_TRUE(call(ctx, "echo", 1, text));
    EXPECT_EQ(text, "hello");                     // the call's argument wins, not the cached answer

    EXPECT_TRUE(ctx.lookup(utils::tokenHash("plain"), v));
    EXPECT_EQ(v.text, "plain");                   // a prop that takes nothing is unaffected
}

TEST_F(Internal_ShowInterpreterTest, NoWordsRendersEverything)
{
    const std::string out = render(NESTED);
    EXPECT_TRUE(has(out, "system"));
    EXPECT_TRUE(has(out, "Hardware"));
    EXPECT_TRUE(has(out, "summary"));
    EXPECT_TRUE(has(out, "port list"));
    EXPECT_TRUE(has(out, "details"));
}

TEST_F(Internal_ShowInterpreterTest, WordSelectsItsElementWhole)
{
    const std::string out = render(NESTED, { "hardware" });
    EXPECT_FALSE(has(out, "system"));
    EXPECT_FALSE(has(out, "details"));
    EXPECT_TRUE(has(out, "Hardware"));
    EXPECT_TRUE(has(out, "summary"));
    EXPECT_TRUE(has(out, "port list"));
}

TEST_F(Internal_ShowInterpreterTest, NestedCmdNarrowsFurther)
{
    const std::string out = render(NESTED, { "hardware", "ports" });
    EXPECT_TRUE(has(out, "Hardware")) << "a section on the path keeps its title";
    EXPECT_TRUE(has(out, "port list"));
    EXPECT_FALSE(has(out, "summary"));
    EXPECT_FALSE(has(out, "system"));
    EXPECT_FALSE(has(out, "details"));
}

TEST_F(Internal_ShowInterpreterTest, SiblingCmdSelectsOnlyItself)
{
    const std::string out = render(NESTED, { "detail" });
    EXPECT_TRUE(has(out, "details"));
    EXPECT_FALSE(has(out, "system"));
    EXPECT_FALSE(has(out, "Hardware"));
}

TEST_F(Internal_ShowInterpreterTest, WordNoCmdMatchesIsPassedOver)
{
    EXPECT_EQ(render(NESTED, { "brief" }), render(NESTED));
    EXPECT_EQ(render(NESTED, { "brief", "hardware" }), render(NESTED, { "hardware" }));
    EXPECT_EQ(render(NESTED, { "hardware", "brief" }), render(NESTED, { "hardware" }));
}

TEST_F(Internal_ShowInterpreterTest, UnmarkedContainerOnThePathShows)
{
    const std::string xml = R"(<show>
        <indent><line cmd="hardware">inner</line><line>beside</line></indent>
        <line>outside</line>
    </show>)";

    const std::string out = render(xml, { "hardware" });
    EXPECT_TRUE(has(out, "inner"));
    EXPECT_FALSE(has(out, "beside"));
    EXPECT_FALSE(has(out, "outside"));
}

TEST_F(Internal_ShowInterpreterTest, KvEntriesSelect)
{
    const std::string xml = R"(<show>
        <line>top</line>
        <kv>
            <e key="Ports" label="ports" cmd="hardware">4</e>
            <e key="Uptime" label="uptime">1d</e>
        </kv>
    </show>)";

    const std::string out = render(xml, { "hardware" });
    EXPECT_TRUE(has(out, "Ports"));
    EXPECT_FALSE(has(out, "Uptime"));
    EXPECT_FALSE(has(out, "top"));
}

TEST_F(Internal_ShowInterpreterTest, MultiWordCmdNeedsItsWordsBackToBack)
{
    const std::string xml = R"(<show>
        <line>other</line>
        <line cmd="interface brief">brief view</line>
    </show>)";

    EXPECT_FALSE(has(render(xml, { "interface", "brief" }), "other"));
    EXPECT_TRUE(has(render(xml, { "interface", "brief" }), "brief view"));
    EXPECT_TRUE(has(render(xml, { "interface" }), "other")) << "half a cmd selects nothing";
}

TEST_F(Internal_ShowInterpreterTest, IfCmdAndUnlessCmdChooseATitleAndKeepTheBody)
{
    const std::string xml = R"(<show>
        <line if-cmd="connected">Connected routes</line>
        <line unless-cmd="connected">Routing table</line>
        <line>shared body</line>
    </show>)";

    const std::string typed = render(xml, { "connected" });
    EXPECT_TRUE(has(typed, "Connected routes"));
    EXPECT_FALSE(has(typed, "Routing table"));
    EXPECT_TRUE(has(typed, "shared body"));

    const std::string bare = render(xml, {});
    EXPECT_FALSE(has(bare, "Connected routes"));
    EXPECT_TRUE(has(bare, "Routing table"));
    EXPECT_TRUE(has(bare, "shared body"));
}

TEST_F(Internal_ShowInterpreterTest, IfCmdSkipsModifiersInBetweenButKeepsOrder)
{
    const std::string xml = R"(<show>
        <line if-cmd="vrf connected">ordered</line>
    </show>)";

    EXPECT_TRUE(has(render(xml, { "vrf", "red", "connected" }), "ordered"));
    EXPECT_FALSE(has(render(xml, { "connected", "vrf" }), "ordered"));
}

TEST_F(Internal_ShowInterpreterTest, LabelNoLongerFilters)
{
    const std::string xml = R"(<show>
        <section label="hardware"><line>labelled</line></section>
        <line>plain</line>
    </show>)";

    const std::string out = render(xml, { "hardware" });
    EXPECT_TRUE(has(out, "labelled"));
    EXPECT_TRUE(has(out, "plain"));
}

TEST_F(Internal_ShowInterpreterTest, CmdPathsTheGrammarHoldsCompile)
{
    EXPECT_EQ(compileError("version", NESTED), "");
    EXPECT_EQ(compileError("version", R"(<show><line cmd="hardware ports">x</line></show>)"), "");
    EXPECT_EQ(compileError("version", R"(<show><line cmd="interface brief">x</line></show>)"), "")
        << "a value between two words of one cmd is not a word";
    EXPECT_EQ(compileError("version", R"(<show><line cmd="ports">x</line></show>)"), "")
        << "a word no cmd matches may come first";
}

TEST_F(Internal_ShowInterpreterTest, CmdPathsTheGrammarLacksAreRejected)
{
    EXPECT_NE(compileError("version", R"(<show><line cmd="hardwre">x</line></show>)").find("cmd 'hardwre'"),
              std::string::npos);
    EXPECT_NE(compileError("version", R"(<show><section cmd="hardware"><line cmd="detail">x</line></section></show>)")
              .find("cmd 'hardware/detail'"), std::string::npos);
    EXPECT_NE(compileError("version", R"(<show><line cmd="version">x</line></show>)").find("cmd 'version'"),
              std::string::npos) << "the action's own word is not one of its words";
}

TEST_F(Internal_ShowInterpreterTest, FormatNoActionRendersIsNotChecked)
{
    TempSources src;
    src.format("version", R"(<show><line>v</line></show>)");
    src.format("unused", R"(<show><line cmd="anything">x</line></show>)");
    EXPECT_NO_THROW(src.compile()) << "'unused' is rendered by no action, so its cmd is never checked";
}

TEST_F(Internal_ShowInterpreterTest, CmdOnlyOnBlocksAndEntries)
{
    EXPECT_NE(compileError("version", R"(<show><line><span cmd="hardware">x</span></line></show>)")
              .find("unknown attribute 'cmd'"), std::string::npos);
}

namespace
{
// Five levels deep, each with a line beside the way down.
constexpr const char* DEEP = R"(<show>
    <line>top</line>
    <section cmd="hardware">
        <title>L1</title>
        <line>beside1</line>
        <section cmd="ports">
            <title>L2</title>
            <line>beside2</line>
            <section cmd="brief">
                <title>L3</title>
                <line>beside3</line>
                <section cmd="counters">
                    <title>L4</title>
                    <line>beside4</line>
                    <line cmd="errors">L5</line>
                </section>
            </section>
        </section>
    </section>
</show>)";
}

TEST_F(Internal_ShowInterpreterTest, EveryDepthSelects)
{
    const std::vector<std::vector<const char*>> paths = {
        { "hardware" },
        { "hardware", "ports" },
        { "hardware", "ports", "brief" },
        { "hardware", "ports", "brief", "counters" },
        { "hardware", "ports", "brief", "counters", "errors" },
    };
    const char* titles[] = { "L1", "L2", "L3", "L4", "L5" };
    const char* besides[] = { "beside1", "beside2", "beside3", "beside4" };

    for (size_t depth = 0; depth < paths.size(); ++depth)
    {
        const std::string out = render(DEEP, paths[depth]);
        SCOPED_TRACE("depth " + std::to_string(depth + 1));

        EXPECT_FALSE(has(out, "top"));

        // Every level on the way keeps its title, and the matched level renders whole, so all show.
        for (const char* title : titles)
            EXPECT_TRUE(has(out, title)) << title;

        // Lines beside the path drop until the words run out, then the rest shows.
        for (size_t i = 0; i < 4; ++i)
            EXPECT_EQ(has(out, besides[i]), i >= depth) << besides[i];
    }
}

TEST_F(Internal_ShowInterpreterTest, DeepPathSkipsAWordMidway)
{
    EXPECT_EQ(render(DEEP, { "hardware", "ports", "detail", "brief", "counters" }),
              render(DEEP, { "hardware", "ports", "brief", "counters" }));
}

TEST_F(Internal_ShowInterpreterTest, DeepPathsAreCheckedAtEveryLevel)
{
    EXPECT_EQ(compileError("version", DEEP), "");
    EXPECT_NE(compileError("version", R"(<show><section cmd="hardware"><section cmd="ports">
        <section cmd="brief"><line cmd="errros">x</line></section></section></section></show>)")
        .find("cmd 'hardware/ports/brief/errros'"), std::string::npos);
    EXPECT_NE(compileError("version", R"(<show><section cmd="hardware"><section cmd="brief">
        <line cmd="ports">x</line></section></section></show>)")
        .find("cmd 'hardware/brief/ports'"), std::string::npos) << "levels in the wrong order";
}

namespace
{

// Renders xml as the "version" format from placeholders.
std::string renderPlaceheld(const std::string& xml)
{
    TempSources src;
    src.format("version", xml);
    command::Image image = src.compile();
    show::Formats formats(image);
    const show::Node root(formats, *formats.find("version"));

    FormatPlaceholders placeholders(root);
    show::ShowContext values = placeholders.context();

    show::formatter::Builder out;
    show::Interpreter(out, values).render(root);
    return out.finish().str();
}

constexpr const char* PORTS = R"(<show>
    <line>${hostname} up ${uptime}</line>
    <table label="ports">
        <col label="type" title="Type"/>
        <col label="speed" title="Speed"/>
        <col label="ifindex" title="Ifindex"/>
        <rows in="${port_type}">
            <cell>${ITEM}</cell>
            <cell>${speed}</cell>
            <cell><join in="${ifindex}" sep=",">${ITEM}</join></cell>
        </rows>
    </table>
    <line if="${mode == 'quoted'}">${port_type.size} types</line>
</show>)";
}

TEST_F(Internal_ShowInterpreterTest, PlaceholdersFillEveryName)
{
    const std::string out = renderPlaceheld(PORTS);
    EXPECT_TRUE(has(out, "<hostname> up <uptime>"));
    EXPECT_TRUE(has(out, "<port_type 1>"));
    EXPECT_TRUE(has(out, "<port_type 3>"));
    EXPECT_FALSE(has(out, "<port_type 4>")) << "lists hold " << FormatPlaceholders::ITEMS;
}

TEST_F(Internal_ShowInterpreterTest, PlaceholdersDifferPerItem)
{
    const std::string out = renderPlaceheld(PORTS);
    EXPECT_TRUE(has(out, "<speed 1>"));
    EXPECT_TRUE(has(out, "<speed 3>"));
    EXPECT_TRUE(has(out, "<ifindex 2 1>,<ifindex 2 2>,<ifindex 2 3>")) << "a list inside a list nests";
}

TEST_F(Internal_ShowInterpreterTest, PlaceholdersSkipWhatIsNotAName)
{
    TempSources src;
    src.format("version", PORTS);
    command::Image image = src.compile();
    show::Formats formats(image);
    FormatPlaceholders placeholders(show::Node(formats, *formats.find("version")));

    // hostname, uptime, port_type, speed, ifindex, mode: no ITEM, no 'quoted', no size.
    EXPECT_EQ(placeholders.count(), 6u);
}

TEST_F(Internal_ShowInterpreterTest, IfCmdTakesOrAndNotAndParentheses)
{
    const std::string xml = R"(<show>
        <line if-cmd="bmp || sr-policy">either</line>
        <line if-cmd="ipv4 &amp;&amp; summary">both</line>
        <line if-cmd="ipv4 &amp;&amp; !summary">ipv4 only</line>
        <line unless-cmd="(bmp || sr-policy) &amp;&amp; ipv4">not that</line>
    </show>)";

    EXPECT_TRUE(has(render(xml, { "bmp" }), "either"));
    EXPECT_TRUE(has(render(xml, { "sr-policy" }), "either"));
    EXPECT_FALSE(has(render(xml, { "summary" }), "either"));

    const std::string both = render(xml, { "ipv4", "summary" });
    EXPECT_TRUE(has(both, "both"));
    EXPECT_FALSE(has(both, "ipv4 only"));
    EXPECT_TRUE(has(render(xml, { "ipv4" }), "ipv4 only"));

    EXPECT_FALSE(has(render(xml, { "bmp", "ipv4" }), "not that"));
    EXPECT_TRUE(has(render(xml, { "bmp" }), "not that"));
}

TEST_F(Internal_ShowInterpreterTest, IfCmdAnchorsPinTheFirstAndLastWord)
{
    const std::string xml = R"(<show>
        <line if-cmd="^all">starts</line>
        <line if-cmd="summary$">ends</line>
        <line if-cmd="^all$">only</line>
        <line if-cmd="^$">nothing</line>
        <line if-cmd="^all summary$">frame</line>
    </show>)";

    const std::string all = render(xml, { "all" });
    EXPECT_TRUE(has(all, "starts"));
    EXPECT_TRUE(has(all, "only"));
    EXPECT_FALSE(has(all, "ends"));
    EXPECT_FALSE(has(all, "nothing"));

    const std::string both = render(xml, { "all", "summary" });
    EXPECT_TRUE(has(both, "starts"));
    EXPECT_TRUE(has(both, "ends"));
    EXPECT_TRUE(has(both, "frame"));
    EXPECT_FALSE(has(both, "only")) << "^all$ is all and nothing else";

    const std::string late = render(xml, { "vrf", "all" });
    EXPECT_FALSE(has(late, "starts")) << "all is not the first word";
    EXPECT_TRUE(has(render(xml, {}), "nothing"));
    EXPECT_FALSE(has(render(xml, { "all" }), "nothing"));
}

TEST_F(Internal_ShowInterpreterTest, BadCommandConditionsAreRejected)
{
    EXPECT_NE(compileError("version", R"(<show><line if-cmd="a ||">x</line></show>)"), "");
    EXPECT_NE(compileError("version", R"(<show><line if-cmd="(a">x</line></show>)"), "");
    EXPECT_NE(compileError("version", R"(<show><line unless-cmd="a ^ b">x</line></show>)"), "");
    EXPECT_EQ(compileError("version", R"(<show><line if-cmd="^a b$ || !c">x</line></show>)"), "");
}

TEST_F(Internal_ShowInterpreterTest, UseRepeatsADefinedRunOfBlocks)
{
    const std::string xml = R"(<show>
        <define name="legend"><line>codes</line><line>more codes</line></define>
        <line>top</line>
        <use name="legend"/>
        <use name="legend" if-cmd="detail"/>
    </show>)";

    const std::string bare = render(xml, {});
    EXPECT_NE(bare.find("top"), std::string::npos);
    size_t count = 0;
    for (size_t at = bare.find("more codes"); at != std::string::npos; at = bare.find("more codes", at + 1)) ++count;
    EXPECT_EQ(count, 1u);

    const std::string detail = render(xml, { "detail" });
    count = 0;
    for (size_t at = detail.find("more codes"); at != std::string::npos; at = detail.find("more codes", at + 1)) ++count;
    EXPECT_EQ(count, 2u) << "the conditional use shows when detail was typed";
}

TEST_F(Internal_ShowInterpreterTest, UsesNestAndTheirErrorsAreNamed)
{
    EXPECT_EQ(compileError("version", R"(<show>
        <define name="inner"><line>i</line></define>
        <define name="outer"><use name="inner"/><line>o</line></define>
        <use name="outer"/></show>)"), "");

    EXPECT_NE(compileError("version", R"(<show><use name="nope"/></show>)").find("no <define>"), std::string::npos);
    EXPECT_NE(compileError("version", R"(<show><define name="a"><line>x</line></define><define name="a"><line>y</line></define></show>)")
                  .find("defined twice"), std::string::npos);
    EXPECT_NE(compileError("version", R"(<show><define name="a"><use name="a"/></define><use name="a"/></show>)")
                  .find("uses itself"), std::string::npos);
    EXPECT_NE(compileError("version", R"(<show><section><define name="a"><line>x</line></define></section></show>)")
                  .find("top level"), std::string::npos);
}

TEST_F(Internal_ShowInterpreterTest, SeveralTitlesPickTheFirstThatShows)
{
    const std::string xml = R"(<show>
        <section>
            <title if-cmd="connected">Connected routes</title>
            <title if-cmd="static">Static routes</title>
            <title>Routing table</title>
            <line>body</line>
        </section>
    </show>)";

    EXPECT_EQ(compileError("version", xml), "");
    EXPECT_TRUE(has(render(xml, { "connected" }), "Connected routes"));
    EXPECT_FALSE(has(render(xml, { "connected" }), "Routing table"));
    EXPECT_TRUE(has(render(xml, { "static" }), "Static routes"));
    EXPECT_TRUE(has(render(xml, {}), "Routing table"));
    EXPECT_FALSE(has(render(xml, {}), "Connected routes"));
}

TEST_F(Internal_ShowInterpreterTest, UseFindsADefineInAnotherFile)
{
    TempSources src;
    src.format("shared", R"(<show><define name="codes"><line>shared codes</line></define></show>)");
    src.format("version", R"(<show><use name="codes"/><line>mine</line></show>)");
    command::Image image = src.compile();
    show::Formats formats(image);

    NoProps::Root root;
    show::ShowContext values = show::ShowContext::of<NoProps>(root);
    show::formatter::Builder out;
    show::Interpreter(out, values).render(show::Node(formats, *formats.find("version")), {});
    const std::string text = out.finish().str();
    EXPECT_TRUE(has(text, "shared codes"));
    EXPECT_TRUE(has(text, "mine"));
}

TEST_F(Internal_ShowInterpreterTest, ADefineInTheSameFileWinsAndSeveralOthersAreAmbiguous)
{
    TempSources own;
    own.format("a", R"(<show><define name="x"><line>from a</line></define></show>)");
    own.format("b", R"(<show><define name="x"><line>from b</line></define><use name="x"/></show>)");
    own.format("version", R"(<show><line>v</line></show>)");
    EXPECT_NO_THROW(own.compile());

    TempSources ambiguous;
    ambiguous.format("a", R"(<show><define name="x"><line>from a</line></define></show>)");
    ambiguous.format("b", R"(<show><define name="x"><line>from b</line></define></show>)");
    ambiguous.format("version", R"(<show><use name="x"/></show>)");
    try
    {
        ambiguous.compile();
        FAIL() << "two other files define x";
    }
    catch (const std::runtime_error& e)
    {
        EXPECT_NE(std::string(e.what()).find("several files"), std::string::npos);
    }
}

namespace
{
// Two names and a count, enough to give the structure a list to walk.
struct NameProps
{
    struct Root {};

    template <typename F>
    static bool visitProp(uint32_t tok, Root&, F&& visitor)
    {
        if (tok == "names"_tok) { visitor(std::vector<std::string>{ "alpha", "beta" }); return true; }
        if (tok == "count"_tok) { visitor(std::string("2")); return true; }
        return false;
    }

    static void scopeOf(uint32_t, std::vector<uint32_t>&) {}
};

std::string renderJson(const std::string& xml, const std::vector<const char*>& typed = {})
{
    TempSources src;
    src.format("version", xml);
    command::Image image = src.compile();
    show::Formats formats(image);

    std::vector<uint32_t> words;
    for (const char* w : typed) words.push_back(utils::tokenHash(w));

    NameProps::Root root;
    show::ShowContext values = show::ShowContext::of<NameProps>(root);
    show::formatter::Builder out;
    show::JsonBuilder document;
    show::Interpreter interpreter(out, values);
    interpreter.emitJson(&document);
    interpreter.render(show::Node(formats, *formats.find("version")), words);
    return document.str(false);
}
}

TEST_F(Internal_ShowInterpreterTest, JsonFollowsTheStructureTheFormatDeclares)
{
    const std::string json = renderJson(R"(<show>
        <section>
            <title>System Info</title>
            <kv>
                <e key="Up time" label="uptime">3600</e>
                <e key="Host name">r1</e>
                <e key="Zero padded">007</e>
                <e key="Is up">true</e>
            </kv>
        </section>
        <table label="names">
            <col title="Name"/>
            <col label="n" title="Count"/>
            <rows in="${names}"><cell>${ITEM}</cell><cell>${count}</cell></rows>
        </table>
    </show>)");

    EXPECT_EQ(json, R"({"system-info":{"uptime":3600,"host-name":"r1","zero-padded":"007","is-up":true},)"
                    R"("names":[{"name":"alpha","n":2},{"name":"beta","n":2}]})");
}

TEST_F(Internal_ShowInterpreterTest, JsonNamesRepeatsListsAndLoneLines)
{
    const std::string json = renderJson(R"(<show>
        <line>hello  </line>
        <repeat in="${names}" label="people">
            <kv><e key="Name">${ITEM}</e></kv>
            <list in="${names}" label="all">${ITEM}</list>
        </repeat>
        <kv><e key="Name">a</e><e key="Name">b</e></kv>
    </show>)");

    EXPECT_EQ(json, R"({"lines":["hello"],"people":[{"name":"alpha","all":["alpha","beta"]},)"
                    R"({"name":"beta","all":["alpha","beta"]}],"name":["a","b"]})");
}

TEST_F(Internal_ShowInterpreterTest, ADerivedLabelIsTheOneShowFmtDrops)
{
    const std::string written = renderJson(R"x(<show>
        <kv><e key="Up time (s)" label="up-time-s">1</e></kv>
        <table label="t"><col title="Peer AS" label="peer-as"/><rows in="${names}"><cell>${count}</cell></rows></table>
    </show>)x");
    const std::string derived = renderJson(R"x(<show>
        <kv><e key="Up time (s)">1</e></kv>
        <table label="t"><col title="Peer AS"/><rows in="${names}"><cell>${count}</cell></rows></table>
    </show>)x");
    EXPECT_EQ(written, derived);
}

TEST_F(Internal_ShowInterpreterTest, TabPadRjustAndCenterFitTheirContent)
{
    const std::string out = render(R"x(<show>
        <line>ab<tab col="6"/>cd</line>
        <line><pad width="5">x</pad>|<rjust width="5">y</rjust>|<center width="5">z</center>|</line>
        <line><pad width="2">toolong</pad>|</line>
    </show>)x");
    EXPECT_NE(out.find("ab    cd"), std::string::npos) << out;
    EXPECT_NE(out.find("x    |    y|  z  |"), std::string::npos) << out;
    EXPECT_NE(out.find("toolong|"), std::string::npos) << out;
}

TEST_F(Internal_ShowInterpreterTest, TableSepDrawsTheRuleUnderTheHeader)
{
    const std::string dash = render(R"x(<show>
        <table sep="dash"><col title="Name" w="6"/><col title="N" w="3"/><rows in="${r}"><cell>a</cell><cell>1</cell></rows></table>
    </show>)x");
    EXPECT_NE(dash.find("Name   N\n------ ---\n"), std::string::npos) << dash;

    const std::string plus = render(R"x(<show>
        <table sep="plus" fill="="><col title="Name" w="6"/><col title="N" w="3"/><rows in="${r}"><cell>a</cell><cell>1</cell></rows></table>
    </show>)x");
    EXPECT_NE(plus.find("======+==="), std::string::npos) << plus;
}

TEST_F(Internal_ShowInterpreterTest, TableIndentAndPrefixShiftTheRows)
{
    const std::string out = render(R"x(<show>
        <table indent="3" no-header="true"><col w="3"/><col/><row><cell>a</cell><cell>b</cell></row></table>
        <table prefix="2" no-header="true"><col w="3"/><col/><row><cell>c</cell><cell>d</cell></row></table>
    </show>)x");
    EXPECT_NE(out.find("   a   b"), std::string::npos) << out;
    EXPECT_NE(out.find("  c   d"), std::string::npos) << out;
}

TEST_F(Internal_ShowInterpreterTest, LegendPrintsItsHeadingAndJoinsInline)
{
    const std::string out = render(R"x(<show>
        <legend heading="Codes: " inline=", " sep=" - " trailing-joiner="true"><e code="L">local</e><e code="C">connected</e></legend>
        <legend heading="Key: " sep=" = " align-codes="true" cont="5"><e code="a">first</e><e code="bb">second</e></legend>
    </show>)x");
    EXPECT_NE(out.find("Codes: L - local, C - connected"), std::string::npos) << out;
    EXPECT_NE(out.find("Key: a  = first\n     bb = second"), std::string::npos) << out;
}

TEST_F(Internal_ShowInterpreterTest, ALegendHeadingWithoutATrailingSpaceGetsOne)
{
    const std::string out = render(R"x(<show>
        <legend heading="Codes:" inline=", "><e code="L">local</e><e code="C">connected</e></legend>
        <legend heading="Keys:" heading-alone="true"><e code="a">first</e></legend>
    </show>)x");
    EXPECT_NE(out.find("Codes: L - local, C - connected"), std::string::npos) << out;
    EXPECT_NE(out.find("Keys:\n  a - first"), std::string::npos) << out;
}

namespace
{
// One row of a table: a name and an address, the address spelled from its bytes by the row reader.
struct RowStat : show::StatBase<RowStat>
{
    RowStat(std::string name, types::IPv4Address address) : row_name(std::move(name)), row_address(address) {}

    const std::string row_name;
    const types::IPv4Address row_address;
};

// A stat publishing a list of rows, which a table's `<rows in="${rows}">` iterates.
struct RowListStat : show::StatBase<RowListStat>
{
    explicit RowListStat(std::vector<RowStat> list) : rows(std::move(list)) {}

    const std::vector<RowStat> rows;
};

// A table whose rows are two cells and nothing else, so its rows are read by position.
constexpr const char* ROW_TABLE = R"x(<show>
    <table label="rows" no-header="true">
        <col label="name"/>
        <col label="address"/>
        <rows in="${rows}">
            <cell>${row_name}</cell>
            <cell>${row_address}</cell>
        </rows>
    </table>
</show>)x";

// The same rows, each led by `P` and its name in a gutter width wide.
std::string prefixedTable(const char* width)
{
    std::string xml = R"x(<show>
        <table label="rows" no-header="true" prefix="PREFIX">
            <col label="name"/>
            <col label="address"/>
            <rows in="${rows}">
                <prefix>P${row_name}</prefix>
                <cell>${row_name}</cell>
                <cell>${row_address}</cell>
            </rows>
        </table>
    </show>)x";
    xml.replace(xml.find("PREFIX"), 6, width);
    return xml;
}

// Compiles xml and calls render with its root while the compiled image is alive.
template <typename Render>
std::string withFormat(const std::string& xml, Render&& render)
{
    TempSources src;
    src.format("version", xml);
    command::Image image = src.compile();
    show::Formats formats(image);
    return render(show::Node(formats, *formats.find("version")));
}

// Takes every page of pager, pageLines lines at most; pageSizes, when given, receives what each held.
std::string drain(show::Pager& pager, size_t pageLines, std::vector<size_t>* pageSizes = nullptr)
{
    std::string text;
    show::formatter::Output page;
    for (bool more = true; more;)
    {
        more = pager.next(page, pageLines);
        if (pageSizes) pageSizes->push_back(page.records.size());
        text += page.str();
    }
    return text;
}

// Renders xml against stat; a table streams when it has at least streamFrom rows.
template <typename S>
std::string renderStat(const std::string& xml, S& stat, size_t streamFrom)
{
    return withFormat(xml, [&](show::Node root) {
        show::ShowContext values = show::ShowContext::ofStat(stat);
        show::formatter::Builder out;
        show::Interpreter interpreter(out, values);
        interpreter.setStreaming(streamFrom);
        interpreter.render(root, {});
        return out.finish().str();
    });
}

// Renders xml the way a show does: through a pager, pageLines lines a page, every table streaming.
template <typename S>
std::string renderPagedStat(const std::string& xml, S& stat, size_t pageLines)
{
    return withFormat(xml, [&](show::Node root) {
        show::ShowContext values = show::ShowContext::ofStat(stat);
        show::Pager pager([&](show::formatter::Builder& builder) {
            show::Interpreter interpreter(builder, values);
            interpreter.setStreaming(0);
            interpreter.render(root, {});
        });
        return drain(pager, pageLines);
    });
}

// Renders xml through a pager with pageLines lines a page, reporting what each page held.
std::string renderPaged(const std::string& xml, size_t pageLines, std::vector<size_t>& pageSizes)
{
    return withFormat(xml, [&](show::Node root) {
        NoProps::Root props;
        show::ShowContext values = show::ShowContext::of<NoProps>(props);
        show::Pager pager([&](show::formatter::Builder& builder) {
            show::Interpreter(builder, values).render(root, {});
        });
        return drain(pager, pageLines, &pageSizes);
    });
}
}

TEST_F(Internal_ShowInterpreterTest, APagerHandsTheShowOutOnePageAtATime)
{
    const std::string whole = render(NESTED);
    for (const size_t pageLines : {size_t{1}, size_t{2}, size_t{3}})
    {
        std::vector<size_t> pages;
        EXPECT_EQ(renderPaged(NESTED, pageLines, pages), whole) << pageLines;
        EXPECT_GT(pages.size(), 1u) << pageLines;
        for (const size_t size : pages) EXPECT_LE(size, pageLines) << pageLines;
    }
}

TEST_F(Internal_ShowInterpreterTest, AStreamedTableWritesTheSameRowsAsAHeldOne)
{
    std::vector<RowStat> rows;
    for (uint32_t at = 0; at < 200; ++at)
        rows.emplace_back("n" + std::to_string(1000 + at), types::IPv4Address(0x0A000100u + at));
    RowListStat stat(std::move(rows));

    const std::string held = renderStat(ROW_TABLE, stat, SIZE_MAX); // nothing streams
    EXPECT_EQ(renderStat(ROW_TABLE, stat, 1), held);                // every table streams
    EXPECT_EQ(renderPagedStat(ROW_TABLE, stat, 7), held);           // and a page at a time

    // The address is spelled from its bytes by the row reader, not copied as a string.
    EXPECT_NE(held.find("10.0.1.0\n"), std::string::npos) << held;
    EXPECT_NE(held.find("10.0.1.199\n"), std::string::npos) << held;
}

TEST_F(Internal_ShowInterpreterTest, ATablePrefixWiderThanTheGutterShiftsTheSameWay)
{
    std::vector<RowStat> rows;
    for (uint32_t at = 0; at < 3; ++at)
        rows.emplace_back("n" + std::to_string(1000 + at), types::IPv4Address(0x0A000100u + at));
    RowListStat stat(std::move(rows));

    // Every row's prefix is six characters wide, so the gutter it is given must place the fields alike.
    const std::string exact = renderStat(prefixedTable("6"), stat, SIZE_MAX);
    EXPECT_EQ(renderStat(prefixedTable("4"), stat, SIZE_MAX), exact);
    EXPECT_EQ(renderStat(prefixedTable("2"), stat, SIZE_MAX), exact);
    EXPECT_EQ(renderStat(prefixedTable("2"), stat, 1), exact);      // streamed
    EXPECT_EQ(renderPagedStat(prefixedTable("2"), stat, 2), exact); // paged and streamed
}

TEST_F(Internal_ShowInterpreterTest, ACellKeepsAdjacentLiteralsAndHonoursBothItsConditions)
{
    // The first cell is always left out; the second has the literal `)(` between its two names.
    constexpr const char* XML = R"x(<show>
        <table label="rows" no-header="true">
            <col label="name"/>
            <col label="pair"/>
            <rows in="${rows}">
                <cell if="${row_name}" unless="${row_name}">${row_name}</cell>
                <cell><paren>${row_name}</paren><paren>${row_address}</paren></cell>
            </rows>
        </table>
    </show>)x";

    std::vector<RowStat> rows;
    for (uint32_t at = 0; at < 3; ++at)
        rows.emplace_back("n" + std::to_string(1000 + at), types::IPv4Address(0x0A000100u + at));
    RowListStat stat(std::move(rows));

    const std::string held = renderStat(XML, stat, SIZE_MAX);
    EXPECT_NE(held.find("(n1000)(10.0.1.0)\n"), std::string::npos) << held;
    EXPECT_EQ(renderStat(XML, stat, 1), held);          // streaming measures the rows first
    EXPECT_EQ(renderPagedStat(XML, stat, 2), held);
}
