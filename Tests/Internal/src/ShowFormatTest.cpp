// ShowFormatTest.cpp

#include <gtest/gtest.h>
#include <command/Compiler.h>
#include <command/show/Formats.h>
#include <registry/action/global/PrivilegedActions.h>
#include <registry/show/ShowViews.h>
#include <utils/TokenHash.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <regex>
#include <unistd.h>

namespace
{
// A grammar and a show directory on disk, since both compilers read files.
class TempSources
{
public:
    TempSources()
    {
        static std::atomic<unsigned> counter{0};
        root = std::filesystem::temp_directory_path()
            / ("showcomp-test-" + std::to_string(::getpid()) + "-" + std::to_string(counter++));
        std::filesystem::create_directories(root / "grammar");
        std::filesystem::create_directories(root / "show");

        std::ofstream(root / "grammar" / "Mode0.json")
            << R"({ "prompt": "(config)#", "commands": [ { "name": "exit", "description": "" } ] })";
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

// Compiles one format named "f" and keeps the image alive for the reader.
struct Compiled
{
    command::Image image;
    show::Formats formats;
    const show::Element* root;

    explicit Compiled(const std::string& xml)
        : image(compileOne(xml)), formats(image), root(formats.find("f")) {}

    static command::Image compileOne(const std::string& xml)
    {
        TempSources src;
        src.format("f", xml);
        return src.compile();
    }

    const show::Element& child(const show::Element& e, size_t i) const { return formats.children(e)[i]; }
};

std::string compileError(const std::string& xml)
{
    try
    {
        Compiled c(xml);
    }
    catch (const std::runtime_error& e)
    {
        return e.what();
    }
    return {};
}
}

class Internal_ShowFormatTest : public ::testing::Test {};

TEST_F(Internal_ShowFormatTest, CompilesAFormatAndReadsItBack)
{
    Compiled c(R"(<show><line color="RED">up <b label="name">${KEY}</b></line></show>)");
    ASSERT_NE(c.root, nullptr);
    EXPECT_EQ(c.root->type, show::Element::Type::SHOW);

    const show::Element& line = c.child(*c.root, 0);
    EXPECT_EQ(line.type, show::Element::Type::LINE);

    const show::Attribute* color = c.formats.attribute(line, show::Attr::COLOR);
    ASSERT_NE(color, nullptr);
    EXPECT_EQ(color->form, show::Form::KEYWORD);
    EXPECT_EQ(color->value, "RED"_tok);

    ASSERT_EQ(line.childSiz, 2u);
    EXPECT_EQ(c.child(line, 0).type, show::Element::Type::TEXT);
    EXPECT_EQ(c.formats.text(c.child(line, 0)), "up ");

    const show::Element& bold = c.child(line, 1);
    const show::Attribute* label = c.formats.attribute(bold, show::Attr::LABEL);
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(c.formats.str(label->value), "name");
    EXPECT_EQ(c.formats.text(c.child(bold, 0)), "${KEY}");
}

TEST_F(Internal_ShowFormatTest, UnknownFormatIsNotFound)
{
    Compiled c("<show/>");
    EXPECT_NE(c.root, nullptr);
    EXPECT_EQ(c.formats.find("missing"), nullptr);
}

TEST_F(Internal_ShowFormatTest, ExpressionAttributesKeepTheirBody)
{
    Compiled c(R"(<show><line if="${UP &amp;&amp; ADMIN}">x</line></show>)");
    const show::Attribute* cond = c.formats.attribute(c.child(*c.root, 0), show::Attr::IF);
    ASSERT_NE(cond, nullptr);
    EXPECT_EQ(cond->form, show::Form::EXPR);
    EXPECT_EQ(c.formats.str(cond->value), "UP && ADMIN");
}

TEST_F(Internal_ShowFormatTest, AttributesAtTheirDefaultAreNotStored)
{
    Compiled c(R"(<show><blank count="1"/><blank count="2"/></show>)");
    EXPECT_EQ(c.child(*c.root, 0).attrSiz, 0u);
    EXPECT_EQ(c.child(*c.root, 1).attrSiz, 1u);
}

TEST_F(Internal_ShowFormatTest, IdenticalSubtreesShareOneRun)
{
    Compiled c(R"(<show><line><span>x</span></line><line><span>x</span></line></show>)");
    const show::Element& a = c.child(*c.root, 0);
    const show::Element& b = c.child(*c.root, 1);
    EXPECT_EQ(a.childOff, b.childOff);
}

TEST_F(Internal_ShowFormatTest, LayoutWhitespaceIsDropped)
{
    Compiled c("<show><line>a \n        b</line></show>");
    EXPECT_EQ(c.formats.text(c.child(c.child(*c.root, 0), 0)), "a b");
}

TEST_F(Internal_ShowFormatTest, RawKeepsItsText)
{
    Compiled c("<show><raw>a\n    b</raw></show>");
    EXPECT_EQ(c.formats.text(c.child(*c.root, 0)), "a\n    b");
}

TEST_F(Internal_ShowFormatTest, HeadAlignAcceptsEitherOrder)
{
    Compiled c(R"(<show><table label="t"><col label="c" h-align="bottom left"/></table></show>)");
    const show::Element& col = c.child(c.child(*c.root, 0), 0);
    const show::Attribute* align = c.formats.attribute(col, show::Attr::H_ALIGN);
    ASSERT_NE(align, nullptr);
    EXPECT_EQ(align->value, "left bottom"_tok);
}

TEST_F(Internal_ShowFormatTest, EntryResolvesByItsParent)
{
    Compiled c(R"(<show><kv><e key="K" label="k">v</e></kv><legend heading="H"><e code="C">c</e></legend></show>)");
    EXPECT_EQ(c.child(c.child(*c.root, 0), 0).type, show::Element::Type::KV_E);
    EXPECT_EQ(c.child(c.child(*c.root, 1), 0).type, show::Element::Type::LEGEND_E);
}

TEST_F(Internal_ShowFormatTest, RejectsMalformedFormats)
{
    EXPECT_NE(compileError("<show><nope/></show>").find("unknown element"), std::string::npos);
    EXPECT_NE(compileError(R"(<show><line colour="RED"/></show>)").find("unknown attribute 'colour'"), std::string::npos);
    EXPECT_NE(compileError("<show><line><pad/></line></show>").find("missing required attribute 'width'"), std::string::npos);
    EXPECT_NE(compileError(R"(<show><blank count="0"/></show>)").find("not a positive integer"), std::string::npos);
    EXPECT_NE(compileError("<show><e/></show>").find("only an entry of"), std::string::npos);
    EXPECT_NE(compileError("<show><kv>text</kv></show>").find("holds text"), std::string::npos);
    EXPECT_NE(compileError("<line/>").find("root must be <show>"), std::string::npos);
}

#if 0 // no longer needed: show::hasView (ShowViews.h) is disabled; see ShowViews.h for why.
TEST(Internal_ShowViewsTest, EveryShowActionHasAView)
{
    constexpr size_t entries = static_cast<size_t>(action::PrivExec::COUNT);
    for (size_t i = 0; i < entries; ++i)
    {
        const std::string_view format = action::showFormat(static_cast<action::PrivExec>(i));
        if (format.empty()) continue;
        EXPECT_TRUE(show::hasView(format)) << "show action " << i << " renders '" << format << "' but no view backs it";
    }
}
#endif // 0
