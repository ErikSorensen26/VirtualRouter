// XmlTest.cpp

#include <gtest/gtest.h>
#include <utils/Xml.hpp>
#include <cstdio>
#include <fstream>
#include <string>

using utils::xml::Element;
using utils::xml::XmlParser;

namespace
{
Element parse(std::string_view text)
{
    return utils::xml::parse(text);
}
}

class Internal_XmlTest : public ::testing::Test {};

// ELEMENTS

TEST_F(Internal_XmlTest, ParsesSelfClosingRoot)
{
    Element e = parse("<a/>");
    EXPECT_EQ(e.element, "a");
    EXPECT_TRUE(e.text.empty());
    EXPECT_EQ(e.size(), 0u);
    EXPECT_FALSE(e.isText());
}

TEST_F(Internal_XmlTest, ParsesEmptyElementPair)
{
    Element e = parse("<a></a>");
    EXPECT_EQ(e.element, "a");
    EXPECT_TRUE(e.text.empty());
    EXPECT_EQ(e.size(), 0u);
}

TEST_F(Internal_XmlTest, ParsesNestedChildrenInOrder)
{
    Element e = parse("<a><b/><c><d/></c><e/></a>");
    ASSERT_EQ(e.size(), 3u);
    EXPECT_EQ(e[0].element, "b");
    EXPECT_EQ(e[1].element, "c");
    EXPECT_EQ(e[2].element, "e");
    ASSERT_EQ(e[1].size(), 1u);
    EXPECT_EQ(e[1][0].element, "d");
}

TEST_F(Internal_XmlTest, AcceptsNameCharacters)
{
    Element e = parse("<show-ip_route.v4:x/>");
    EXPECT_EQ(e.element, "show-ip_route.v4:x");
}

TEST_F(Internal_XmlTest, AcceptsWhitespaceBeforeEndTagClose)
{
    EXPECT_EQ(parse("<a></a  >").element, "a");
}

// ATTRIBUTES

TEST_F(Internal_XmlTest, ParsesAttributesInOrder)
{
    Element e = parse(R"(<f ref="routerId" color='state' width = "15"/>)");
    ASSERT_EQ(e.attributes.size(), 3u);
    EXPECT_EQ(e.attributes[0].first, "ref");
    EXPECT_EQ(e.attributes[1].first, "color");
    EXPECT_EQ(e.attributes[2].first, "width");
    EXPECT_EQ(*e.attr("ref"), "routerId");
    EXPECT_EQ(*e.attr("color"), "state");
    EXPECT_EQ(*e.attr("width"), "15");
}

TEST_F(Internal_XmlTest, AttrReturnsNullWhenMissing)
{
    EXPECT_EQ(parse(R"(<f ref="a"/>)").attr("nope"), nullptr);
}

TEST_F(Internal_XmlTest, AttributeValueDecodesReferences)
{
    Element e = parse(R"(<f v="a&lt;b&amp;&quot;c&quot;&#65;"/>)");
    EXPECT_EQ(*e.attr("v"), "a<b&\"c\"A");
}

TEST_F(Internal_XmlTest, AttributeValueKeepsOtherQuote)
{
    EXPECT_EQ(*parse(R"(<f v='say "hi"'/>)").attr("v"), "say \"hi\"");
}

TEST_F(Internal_XmlTest, EmptyAttributeValue)
{
    EXPECT_EQ(*parse(R"(<f v=""/>)").attr("v"), "");
}

TEST_F(Internal_XmlTest, ThrowsOnDuplicateAttribute)
{
    EXPECT_THROW(parse(R"(<f a="1" a="2"/>)"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnUnquotedAttribute)
{
    EXPECT_THROW(parse("<f a=1/>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnAttributeWithoutSeparatingSpace)
{
    EXPECT_THROW(parse(R"(<f a="1"b="2"/>)"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnLessThanInAttribute)
{
    EXPECT_THROW(parse(R"(<f a="<"/>)"), std::runtime_error);
}

// TEXT AND MIXED CONTENT

TEST_F(Internal_XmlTest, TextOnlyElementLandsInText)
{
    Element e = parse("<h>Neighbor ID     Pri   State</h>");
    EXPECT_EQ(e.text, "Neighbor ID     Pri   State");
    EXPECT_EQ(e.size(), 0u);
}

// Text before the first child goes in text; later runs become text nodes, so order survives.
TEST_F(Internal_XmlTest, MixedContentKeepsOrder)
{
    Element e = parse(R"(<row>Up <field ref="a"/> of <field ref="b"/>.</row>)");
    EXPECT_EQ(e.text, "Up ");
    ASSERT_EQ(e.size(), 4u);
    EXPECT_EQ(e[0].element, "field");
    EXPECT_TRUE(e[1].isText());
    EXPECT_EQ(e[1].text, " of ");
    EXPECT_EQ(e[2].element, "field");
    EXPECT_TRUE(e[3].isText());
    EXPECT_EQ(e[3].text, ".");
}

TEST_F(Internal_XmlTest, IndentationWhitespaceIsDropped)
{
    Element e = parse("<a>\n  <b/>\n  <c/>\n</a>");
    EXPECT_TRUE(e.text.empty());
    ASSERT_EQ(e.size(), 2u);
    EXPECT_EQ(e[0].element, "b");
    EXPECT_EQ(e[1].element, "c");
}

// Whitespace without a line break is content, so a single space between fields survives.
TEST_F(Internal_XmlTest, InlineWhitespaceIsKept)
{
    Element e = parse("<a><b/> <c/></a>");
    ASSERT_EQ(e.size(), 3u);
    EXPECT_TRUE(e[1].isText());
    EXPECT_EQ(e[1].text, " ");
}

TEST_F(Internal_XmlTest, TextKeepsLeadingAndTrailingSpaces)
{
    EXPECT_EQ(parse("<a>  x  </a>").text, "  x  ");
}

TEST_F(Internal_XmlTest, CommentDoesNotSplitText)
{
    Element e = parse("<a>one<!-- skip -->two</a>");
    EXPECT_EQ(e.text, "onetwo");
    EXPECT_EQ(e.size(), 0u);
}

TEST_F(Internal_XmlTest, ProcessingInstructionInContentIsSkipped)
{
    EXPECT_EQ(parse("<a>x<?pi data?>y</a>").text, "xy");
}

// REFERENCES AND CDATA

TEST_F(Internal_XmlTest, DecodesPredefinedEntities)
{
    EXPECT_EQ(parse("<a>&lt;&gt;&amp;&quot;&apos;</a>").text, "<>&\"'");
}

TEST_F(Internal_XmlTest, DecodesDecimalAndHexReferences)
{
    EXPECT_EQ(parse("<a>&#65;&#x42;&#x63;</a>").text, "ABc");
}

TEST_F(Internal_XmlTest, DecodesReferencesAsUtf8)
{
    EXPECT_EQ(parse("<a>&#xE9;&#x20AC;&#x1F600;</a>").text, "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
}

TEST_F(Internal_XmlTest, ThrowsOnUnknownEntity)
{
    EXPECT_THROW(parse("<a>&nbsp;</a>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnUnterminatedReference)
{
    EXPECT_THROW(parse("<a>&amp</a>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnBadCharacterReference)
{
    EXPECT_THROW(parse("<a>&#xZZ;</a>"), std::runtime_error);
    EXPECT_THROW(parse("<a>&#;</a>"), std::runtime_error);
    EXPECT_THROW(parse("<a>&#0;</a>"), std::runtime_error);
    EXPECT_THROW(parse("<a>&#xD800;</a>"), std::runtime_error);
    EXPECT_THROW(parse("<a>&#x110000;</a>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, CdataIsKeptVerbatim)
{
    EXPECT_EQ(parse("<a><![CDATA[<b>&amp;</b>]]></a>").text, "<b>&amp;</b>");
}

// CDATA forces whitespace through even when it would otherwise count as indentation.
TEST_F(Internal_XmlTest, CdataWhitespaceIsKept)
{
    EXPECT_EQ(parse("<a><![CDATA[\n  ]]></a>").text, "\n  ");
}

TEST_F(Internal_XmlTest, CdataJoinsSurroundingText)
{
    EXPECT_EQ(parse("<a>x<![CDATA[<y>]]>z</a>").text, "x<y>z");
}

TEST_F(Internal_XmlTest, ThrowsOnUnterminatedCdata)
{
    EXPECT_THROW(parse("<a><![CDATA[x</a>"), std::runtime_error);
}

// PROLOG AND TRAILING DATA

TEST_F(Internal_XmlTest, AcceptsDeclarationCommentsAndBom)
{
    Element e = parse("\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!-- c -->\n<a/>\n<!-- after -->\n");
    EXPECT_EQ(e.element, "a");
}

TEST_F(Internal_XmlTest, AcceptsCrlfDocument)
{
    Element e = parse("<a>\r\n  <b x=\"1\"/>\r\n</a>\r\n");
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].element, "b");
}

TEST_F(Internal_XmlTest, ThrowsOnSecondRoot)
{
    EXPECT_THROW(parse("<a/><b/>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnTextAfterRoot)
{
    EXPECT_THROW(parse("<a/>x"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnEmptyDocument)
{
    EXPECT_THROW(parse(""), std::runtime_error);
    EXPECT_THROW(parse("  \n"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnDoctype)
{
    EXPECT_THROW(parse("<!DOCTYPE a><a/>"), std::runtime_error);
}

// MALFORMED STRUCTURE

TEST_F(Internal_XmlTest, ThrowsOnMismatchedEndTag)
{
    EXPECT_THROW(parse("<a></b>"), std::runtime_error);
    EXPECT_THROW(parse("<a><b></a></b>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnUnterminatedElement)
{
    EXPECT_THROW(parse("<a>"), std::runtime_error);
    EXPECT_THROW(parse("<a><b/>"), std::runtime_error);
    EXPECT_THROW(parse("<a"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnUnterminatedComment)
{
    EXPECT_THROW(parse("<a><!-- x</a>"), std::runtime_error);
}

TEST_F(Internal_XmlTest, ThrowsOnBadName)
{
    EXPECT_THROW(parse("<1a/>"), std::runtime_error);
    EXPECT_THROW(parse("< a/>"), std::runtime_error);
}

// The parser reports the byte offset it stopped at, so errors point at input.
TEST_F(Internal_XmlTest, ErrorMessageNamesByteOffset)
{
    try
    {
        parse("<a><b></a>");
        FAIL() << "expected a parse error";
    }
    catch (const std::runtime_error& e)
    {
        EXPECT_NE(std::string(e.what()).find("xml parse error at byte"), std::string::npos);
    }
}

// ACCESS

TEST_F(Internal_XmlTest, AtThrowsPastLastChild)
{
    Element e = parse("<a><b/></a>");
    EXPECT_EQ(e.at(0).element, "b");
    EXPECT_THROW(e.at(1), std::out_of_range);
    EXPECT_THROW(e[1], std::out_of_range);
}

TEST_F(Internal_XmlTest, IteratesChildrenInOrder)
{
    Element e = parse("<a><x/><y/><z/></a>");
    std::string names;
    for (const Element& c : e) names += c.element;
    EXPECT_EQ(names, "xyz");
}

TEST_F(Internal_XmlTest, MutableIterationEditsInPlace)
{
    Element e = parse("<a><x/><y/></a>");
    for (Element& c : e) c.setAttr("seen", "1");
    EXPECT_EQ(*e[0].attr("seen"), "1");
    EXPECT_EQ(*e[1].attr("seen"), "1");
}

// OWNERSHIP

// Elements copy the text they came from, so they stay valid once it is gone.
TEST_F(Internal_XmlTest, ElementOutlivesSourceText)
{
    Element e;
    {
        std::string text = R"(<a v="value">text</a>)";
        e = parse(text);
    }
    EXPECT_EQ(*e.attr("v"), "value");
    EXPECT_EQ(e.text, "text");
}

TEST_F(Internal_XmlTest, ElementIsCopyable)
{
    Element a = parse("<a><b/></a>");
    Element b = a;
    EXPECT_EQ(b[0].element, "b");
    EXPECT_EQ(a[0].element, "b");
}

// FILE LOADING

class Internal_XmlLoadTest : public ::testing::Test
{
protected:
    void TearDown() override
    {
        if (!path.empty()) std::remove(path.c_str());
    }

    // Writes text to a scratch file and returns its path.
    std::string writeTemp(const std::string& text)
    {
        path = std::string(::testing::TempDir()) + "Internal_XmlLoadTest.xml";
        std::ofstream f(path, std::ios::binary);
        f << text;
        f.close();
        return path;
    }

    std::string path;
};

TEST_F(Internal_XmlLoadTest, LoadsDocumentFromFile)
{
    Element e = utils::xml::load(writeTemp(R"(<show name="ospf"><row/></show>)"));
    EXPECT_EQ(*e.attr("name"), "ospf");
    EXPECT_EQ(e.size(), 1u);
}

TEST_F(Internal_XmlLoadTest, ThrowsWhenFileMissing)
{
    EXPECT_THROW(utils::xml::load("/nonexistent/path/to/file.xml"), std::runtime_error);
}

TEST_F(Internal_XmlLoadTest, ThrowsOnMalformedFile)
{
    EXPECT_THROW(utils::xml::load(writeTemp("<a>")), std::runtime_error);
}

TEST_F(Internal_XmlLoadTest, ThrowsOnEmptyFile)
{
    EXPECT_THROW(utils::xml::load(writeTemp("")), std::runtime_error);
}

// PARSER REUSE

TEST_F(Internal_XmlTest, ParserInstanceParsesOneDocument)
{
    XmlParser p("<a/>");
    EXPECT_EQ(p.parseDocument().element, "a");
}

// BUILDER / WRITER

TEST_F(Internal_XmlTest, BuildsTreeByChaining)
{
    Element e = Element::make("table")
        .setAttr("key", "nbr")
        .push(Element::make("col").setText("ID"))
        .push(Element::make("col").setText("State"));
    EXPECT_EQ(e.element, "table");
    EXPECT_EQ(*e.attr("key"), "nbr");
    ASSERT_EQ(e.size(), 2u);
    EXPECT_EQ(e[1].text, "State");
}

TEST_F(Internal_XmlTest, SetAttrReplacesExisting)
{
    Element e = Element::make("a").setAttr("x", "1").setAttr("y", "2");
    e.setAttr("x", "3");
    ASSERT_EQ(e.attributes.size(), 2u);
    EXPECT_EQ(e.attributes[0].first, "x");
    EXPECT_EQ(*e.attr("x"), "3");
}

TEST_F(Internal_XmlTest, TextNodeHasNoTag)
{
    Element t = Element::textNode("hi");
    EXPECT_TRUE(t.isText());
    EXPECT_EQ(t.text, "hi");
}

TEST_F(Internal_XmlTest, DumpsCompact)
{
    Element e = Element::make("a").setAttr("x", "1").push(Element::make("b")).push(Element::make("c").setText("t"));
    EXPECT_EQ(e.dump(), R"(<a x="1"><b/><c>t</c></a>)");
}

TEST_F(Internal_XmlTest, DumpsIndented)
{
    Element e = Element::make("a").push(Element::make("b").push(Element::make("c"))).push(Element::make("d").setText("t"));
    EXPECT_EQ(e.dump(2), "<a>\n  <b>\n    <c/>\n  </b>\n  <d>t</d>\n</a>");
}

// Indenting an element with text would change its content, so mixed content stays inline.
TEST_F(Internal_XmlTest, DumpKeepsMixedContentInline)
{
    Element e = Element::make("a").push(Element::make("row").setText("Up ").push(Element::make("f")).push(Element::textNode(" of")));
    EXPECT_EQ(e.dump(2), "<a>\n  <row>Up <f/> of</row>\n</a>");
}

TEST_F(Internal_XmlTest, DumpEscapesTextAndAttributes)
{
    Element e = Element::make("a").setAttr("v", "\"<&>\n").setText("<&>\"");
    EXPECT_EQ(e.dump(), R"(<a v="&quot;&lt;&amp;&gt;&#10;">&lt;&amp;&gt;"</a>)");
}

TEST_F(Internal_XmlTest, BuiltTreeRoundTrips)
{
    Element e = Element::make("show").setAttr("name", "a \"b\" & c")
        .push(Element::make("header").setText("ID  State"))
        .push(Element::make("row").setText("Up ").push(Element::make("field").setAttr("ref", "x")).push(Element::textNode(" < y")));
    for (int indent : {-1, 2})
    {
        const std::string text = e.dump(indent);
        Element back = parse(text);
        EXPECT_EQ(back.dump(indent), text);
        EXPECT_EQ(*back.attr("name"), "a \"b\" & c");
        EXPECT_EQ(back[1][1].text, " < y");
    }
}

// REAL SHOW FORMAT SHAPE

// A show layout as it would be written by hand: indented, mixed content, CDATA, comments.
TEST_F(Internal_XmlTest, ParsesShowFormatShape)
{
    Element e = parse(R"(<?xml version="1.0"?>
<show command="show ip ospf neighbor">
  <!-- header row -->
  <header>Neighbor ID     Pri   State           Dead Time   Address         Interface</header>
  <table key="neighbors">
    <row><field ref="routerId" width="16"/> <field ref="priority" width="5"/> <field ref="state" color="state"/></row>
  </table>
  <footer><![CDATA[  * = <flagged>]]></footer>
</show>
)");
    EXPECT_EQ(*e.attr("command"), "show ip ospf neighbor");
    ASSERT_EQ(e.size(), 3u);
    EXPECT_EQ(e[0].element, "header");
    EXPECT_EQ(e[1].element, "table");
    EXPECT_EQ(e[2].text, "  * = <flagged>");

    const Element& row = e[1][0];
    ASSERT_EQ(row.size(), 5u);
    EXPECT_EQ(*row[0].attr("ref"), "routerId");
    EXPECT_EQ(row[1].text, " ");
    EXPECT_EQ(*row[4].attr("color"), "state");
}
