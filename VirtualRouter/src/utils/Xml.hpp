/**
 * @file Xml.hpp
 * @brief A small recursive-descent XML reader, with a builder and writer.
 * @ingroup UTILS
 */

#ifndef XML_HPP
#define XML_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <charconv>
#include <vector>
#include <utility>
#include <stdexcept>

#include "TextCursor.hpp"

namespace utils::xml
{
/**
 * @brief One parsed XML element, or one run of text inside mixed content.
 * @ingroup UTILS
 *
 * The XML counterpart to JsonNode: text parses into a tree of these, and a tree can also be built in code through
 * make(), setAttr() and push(), then written back to text with dump(). As with JsonNode, an element owns its
 * children by value and copies every string it parses, so the tree outlives the text it came from.
 *
 * A node with an empty @ref element is a text node: only its @ref text is meaningful. Every other node is an
 * element, whose content is @ref text followed by @ref children, always in that order: the parser puts the text
 * before the first child element into @c text and every later run of text into a text node among the children, so
 * mixed content such as `<row>Up <field ref="a"/> of <field ref="b"/></row>` keeps its interleaving. A text-only
 * element therefore lands entirely in @c text, with no children.
 *
 * A run of text that is only whitespace and contains a line break is treated as indentation and dropped by the
 * parser. Whitespace-only runs without a line break are kept, so the single space in `<a/> <b/>` survives. Anything
 * else is kept verbatim; wrap text in CDATA to force it through untouched.
 */
struct Element
{
    std::string element;                                         ///< Tag name; empty for a text node.
    std::vector<std::pair<std::string, std::string>> attributes; ///< Name/value pairs in document order.
    std::string text;                                            ///< Decoded text; leading content on an element.
    std::vector<Element> children;                               ///< Child elements and later text runs, in order.

    /**
     * @brief Tells whether this node is a text run rather than an element.
     *
     * A text node is distinguished only by an empty @c element; it carries no tag, no attributes and no children,
     * and only @c text is meaningful on it.
     *
     * @return True for a text node, false for every tagged element (even one with no content of its own).
     */
    bool isText() const { return element.empty(); }

    /**
     * @brief Counts this element's children.
     *
     * Only @ref children is counted; the leading @ref text is separate and has no index of its own, so a
     * text-only element reports 0 even though it has content.
     *
     * @return Number of children, 0 for a leaf or a text-only element.
     */
    size_t size() const
    {
        return children.size();
    }

    /**
     * @brief The i-th child, by position.
     * @throws std::out_of_range when @p i is past the last child.
     */
    const Element& at(size_t i) const
    {
        if (i >= children.size())
            throw std::out_of_range("utils::xml::Element: child ordinal out of range");
        return children[i];
    }

    /**
     * @brief The i-th child, by position, for modification.
     * @throws std::out_of_range when @p i is past the last child.
     */
    Element& at(size_t i)
    {
        if (i >= children.size())
            throw std::out_of_range("utils::xml::Element: child ordinal out of range");
        return children[i];
    }

    /**
     * @brief The i-th child, by position; the operator form of at().
     *
     * @param i Index of the child, from 0 to size() - 1.
     * @return The child.
     *
     * @throws std::out_of_range when @p i is at or past size().
     */
    const Element& operator[](size_t i) const
    {
        return children.at(i);
    }

    /**
     * @brief Lets `for (const Element& child : element)` walk the children in document order.
     * @return An iterator to the first child; equal to end() when there are none.
     */
    std::vector<Element>::const_iterator begin() const { return children.begin(); }

    /**
     * @brief The end of the const child range begin() starts.
     * @return An iterator one past the last child.
     */
    std::vector<Element>::const_iterator end() const { return children.end(); }

    /**
     * @brief Lets `for (Element& child : element)` walk and modify the children in document order.
     * @return An iterator to the first child; equal to end() when there are none.
     */
    std::vector<Element>::iterator begin() { return children.begin(); }

    /**
     * @brief The end of the mutable child range begin() starts.
     * @return An iterator one past the last child.
     */
    std::vector<Element>::iterator end() { return children.end(); }

    /**
     * @brief Looks up an attribute by name, without throwing.
     *
     * Attributes are scanned linearly; elements carry only a handful.
     *
     * @return The value, or nullptr when absent. Valid only as long as this
     *         element is and its attributes are not added to.
     */
    const std::string* attr(std::string_view name) const
    {
        for (const auto& [k, v] : attributes)
            if (k == name) return &v;
        return nullptr;
    }

    /**
     * @brief Starts a new element to build up in code.
     *
     * The returned element has @p tag as its name and nothing else: no attributes, text or children. Chain
     * setAttr(), setText() and push() on it to fill it in, or assign into its fields directly.
     *
     * @param tag The element's tag name.
     * @return The empty element.
     */
    static Element make(std::string_view tag) { Element e; e.element = tag; return e; }

    /**
     * @brief Builds a standalone text node.
     *
     * Used to interleave literal text with element children when building a tree in code, the way the parser
     * does for mixed content read from a document.
     *
     * @param v The text, copied into the node.
     * @return A node with an empty @c element and @c text set to a copy of @p v.
     */
    static Element textNode(std::string_view v) { Element e; e.text = v; return e; }

    /**
     * @brief Sets one attribute, adding it if it is not already present.
     *
     * Scans the existing attributes for @p name; if found, its value is overwritten in place, otherwise a new
     * attribute is appended. The result either way is that the element carries exactly one attribute called
     * @p name, holding @p value.
     *
     * @param name  Attribute name.
     * @param value New value.
     * @return This element, for chaining further calls.
     */
    Element& setAttr(std::string_view name, std::string_view value) &
    {
        for (auto& [k, v] : attributes)
            if (k == name) { v = value; return *this; }
        attributes.emplace_back(name, value);
        return *this;
    }

    /**
     * @brief Same as setAttr(), for a temporary.
     *
     * Lets a chain such as `Element::make("a").setAttr(...).setAttr(...)` move the element along instead of
     * copying it at each step.
     *
     * @param name  Attribute name.
     * @param value New value.
     * @return This element, moved, for chaining further calls.
     */
    Element&& setAttr(std::string_view name, std::string_view value) && { setAttr(name, value); return std::move(*this); }

    /**
     * @brief Replaces the leading text, written before any children.
     *
     * Overwrites whatever text was set before, including by the parser; there is only one leading-text slot per element.
     *
     * @param txt The new leading text.
     * @return This element, for chaining further calls.
     */
    Element& setText(std::string_view txt) & { text = txt; return *this; }

    /**
     * @brief Same as setText(), for a temporary; see setAttr()'s rvalue overload for why.
     *
     * @param txt The new leading text.
     * @return This element, moved, for chaining further calls.
     */
    Element&& setText(std::string_view txt) && { setText(txt); return std::move(*this); }

    /**
     * @brief Appends a child.
     *
     * @param child An element to nest, or a textNode() to interleave literal text among the children.
     * @return This element, for chaining further calls.
     */
    Element& push(Element child) & { children.push_back(std::move(child)); return *this; }

    /**
     * @brief Same as push(), for a temporary; see setAttr()'s rvalue overload for why.
     *
     * @param child An element to nest, or a textNode() to interleave literal text among the children.
     * @return This element, moved, for chaining further calls.
     */
    Element&& push(Element child) && { children.push_back(std::move(child)); return std::move(*this); }

    /**
     * @brief Serializes this element to XML text, without an XML declaration.
     * @param indent Spaces per level; negative writes everything on one line.
     *        Elements holding text are always written inline, since indenting
     *        them would change their content.
     */
    std::string dump(int indent = -1) const;
};

/**
 * @brief Serializes an @ref Element tree to text.
 * @ingroup UTILS
 *
 * Used through @ref Element::dump rather than directly. One instance accumulates one document into @c out; write()
 * may be called more than once to build up a sequence of sibling fragments.
 *
 * An element with no text and no children is a self-closing tag. Otherwise, an element is "mixed" when it has its
 * own leading text or any text-node child, and a mixed element is always written inline, on one line with no
 * indentation added: inserting a line break or spaces into its content would change what it means. A non-mixed
 * element's children are instead each put on their own indented line, per the constructor's @c spaces.
 */
class XmlWriter
{
public:
    /**
     * @brief An empty writer at indentation level 0.
     * @param spaces Spaces per level; negative means compact (everything on one line, no indentation added).
     */
    explicit XmlWriter(int spaces) : indent(spaces) {}

    /**
     * @brief Writes one node and, recursively, everything under it.
     *
     * A text node is written as escaped text with nothing around it. An element is written as a tag, its attributes,
     * and then its content per the class description's mixed-content rule.
     *
     * @param n     The node to write.
     * @param depth Indentation level of @p n itself, in units of the constructor's @c spaces; children are written
     *              one level deeper.
     */
    void write(const Element& n, int depth = 0)
    {
        if (n.isText())
        {
            writeEscaped(n.text, false);
            return;
        }

        out.push_back('<');
        out += n.element;
        for (const auto& [k, v] : n.attributes)
        {
            out.push_back(' ');
            out += k;
            out += "=\"";
            writeEscaped(v, true);
            out.push_back('"');
        }

        if (n.text.empty() && n.children.empty())
        {
            out += "/>";
            return;
        }
        out.push_back('>');

        bool mixed = !n.text.empty();
        for (const Element& c : n.children)
            if (c.isText()) mixed = true;

        writeEscaped(n.text, false);
        for (const Element& c : n.children)
        {
            if (!mixed) newline(depth + 1);
            write(c, depth + 1);
        }
        if (!mixed) newline(depth);

        out += "</";
        out += n.element;
        out.push_back('>');
    }

    /**
     * @brief Takes the finished document out of the writer.
     *
     * Moves rather than copies, since the writer has no further use for its buffer once the caller has it; the
     * writer is empty afterwards and ready to accumulate a fresh document if write() is called again.
     *
     * @return The text written so far.
     */
    std::string take() { return std::move(out); }

private:
    int indent;      ///< Spaces per level, or negative for compact output.
    std::string out; ///< Accumulated text.

    /**
     * @brief Starts a new line, indented for a given nesting depth.
     *
     * In compact mode (negative @c indent) this does nothing, which is what keeps compact output on one line.
     *
     * @param depth Nesting level to indent to, in units of @c indent.
     */
    void newline(int depth)
    {
        if (indent < 0) return;
        out.push_back('\n');
        out.append(static_cast<size_t>(depth) * static_cast<size_t>(indent), ' ');
    }

    /**
     * @brief Writes text with the characters XML requires escaped.
     *
     * `&`, `<` and `>` are always escaped. Inside an attribute value, `"`, and the whitespace characters a
     * reader would otherwise normalise away (newline, carriage return, tab), are also escaped by numeric
     * character reference, so the value round-trips exactly.
     *
     * @param v     The text to escape and append to the output.
     * @param inAttr True when @p v is an attribute value rather than element content.
     */
    void writeEscaped(std::string_view v, bool inAttr)
    {
        for (char c : v)
        {
            switch (c)
            {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"':  if (inAttr) out += "&quot;"; else out.push_back(c); break;
                case '\n': if (inAttr) out += "&#10;";  else out.push_back(c); break;
                case '\r': if (inAttr) out += "&#13;";  else out.push_back(c); break;
                case '\t': if (inAttr) out += "&#9;";   else out.push_back(c); break;
                default:   out.push_back(c);
            }
        }
    }
};

inline std::string Element::dump(int indent) const
{
    XmlWriter w(indent);
    w.write(*this);
    return w.take();
}

/**
 * @brief Recursive-descent parser turning XML text into an @ref Element tree.
 * @ingroup UTILS
 *
 * One instance parses one document and is discarded; callers normally go
 * through @ref parse or @ref load. Nesting is carried by the C++ call stack.
 *
 * The text is borrowed, not copied, and must outlive the parse. Parsed strings
 * are copied out into their nodes, so the resulting tree does not.
 *
 * Anything malformed throws @c std::runtime_error naming the byte offset. There is no partially built tree: a
 * document either parses completely or the call throws.
 *
 * Known deviations from the spec:
 * - DOCTYPE and other markup declarations are rejected rather than parsed, so
 *   only the five predefined entities and numeric references exist.
 * - Attribute values are not whitespace-normalised; a literal tab or newline in
 *   one is kept as is.
 * - Namespaces are not resolved; a prefixed name like `a:b` is just a name.
 * - Encoding declarations are ignored; the text is taken to be UTF-8.
 */
class XmlParser : TextCursor
{
public:
    /**
     * @brief Binds a parser to the text to read.
     * @param text Borrowed for the lifetime of the parse; must outlive this parser.
     */
    explicit XmlParser(std::string_view text) : TextCursor(text, "xml") {}

    /**
     * @brief Parses the text as one complete XML document.
     *
     * Accepts an optional XML declaration, comments and processing instructions
     * around exactly one root element; anything else after the root is an error.
     *
     * @return The root element, owning the whole tree.
     * @throws std::runtime_error on any malformed input, naming the byte offset.
     */
    Element parseDocument()
    {
        if (startsWith("\xEF\xBB\xBF")) pos += 3;
        skipMisc();
        if (peek() != '<') fail("expected root element");
        Element root = parseElement();
        skipMisc();
        if (pos != s.size()) fail("trailing data after root element");
        return root;
    }

private:
    /**
     * @brief Advances the cursor past the next occurrence of a literal substring.
     *
     * Used to skip the body of a comment or processing instruction once its opener is known to be consumed, up
     * to and including its closer.
     *
     * @param term The closing text to search for, such as "-->".
     * @param what The failure message to use if @p term never appears before the end of the input.
     */
    void skipPast(std::string_view term, const char* what)
    {
        const size_t at = s.find(term, pos);
        if (at == std::string_view::npos) fail(what);
        pos = at + term.size();
    }

    /**
     * @brief Skips everything that may appear between declarations and the root element, or after it.
     *
     * Whitespace, comments and processing instructions are all skipped in a loop, so any mix and count of them
     * is accepted. A DOCTYPE or other markup declaration is rejected outright, since it is not supported.
     */
    void skipMisc()
    {
        while (true)
        {
            skipWhitespace();
            if (consumeLiteral("<!--")) skipPast("-->", "unterminated comment");
            else if (consumeLiteral("<?")) skipPast("?>", "unterminated processing instruction");
            else if (startsWith("<!")) fail("DOCTYPE and markup declarations are not supported");
            else return;
        }
    }

    /**
     * @brief Tells whether a byte may start an XML name.
     *
     * ASCII letters, underscore and colon are name starters; bytes at or above 0x80 are also accepted, so a
     * multi-byte UTF-8 name character passes through without this parser having to decode UTF-8 itself.
     *
     * @param c The byte to test.
     * @return True when @p c may begin a tag or attribute name.
     */
    static bool isNameStart(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':' ||
               static_cast<unsigned char>(c) >= 0x80;
    }

    /**
     * @brief Tells whether a byte may continue an XML name, after its first character.
     *
     * Everything isNameStart() accepts, plus digits, '-' and '.', which may not start a name but may appear
     * later in one.
     *
     * @param c The byte to test.
     * @return True when @p c may appear after the first character of a tag or attribute name.
     */
    static bool isNameChar(char c)
    {
        return isNameStart(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
    }

    /**
     * @brief Parses one tag or attribute name at the cursor.
     *
     * @return The name.
     * @throws std::runtime_error when the byte at the cursor cannot start a name.
     */
    std::string parseName()
    {
        if (!isNameStart(peek())) fail("expected a name");
        const size_t start = pos;
        while (pos < s.size() && isNameChar(s[pos])) ++pos;
        return std::string(s.substr(start, pos - start));
    }

    /**
     * @brief Parses one element, from its '<' through its end tag or '/>'.
     * @throws std::runtime_error on a malformed tag, a duplicate attribute, bad content, or an end tag
     *         naming a different element.
     */
    Element parseElement()
    {
        expect('<');
        Element e;
        e.element = parseName();
        parseAttributes(e);
        if (consumeLiteral("/>")) return e;
        expect('>');

        parseContent(e);

        pos += 2; // "</", left at the cursor by parseContent
        if (parseName() != e.element) fail("end tag does not match <" + e.element + ">");
        skipWhitespace();
        expect('>');
        return e;
    }

    /**
     * @brief Parses zero or more `name="value"` attributes onto an element.
     *
     * Stops at the tag's closing '>' or '/>', leaving the cursor there without consuming it. Each attribute must
     * be preceded by whitespace; a character reference inside a quoted value is decoded, but a literal '<' is
     * rejected outright.
     *
     * @param e The element to add the parsed attributes to, in the order they appear.
     *
     * @throws std::runtime_error on a missing separating space, a malformed `name=value`, an unterminated or
     *         unquoted value, a literal '<' in a value, or a name repeated on the same tag.
     */
    void parseAttributes(Element& e)
    {
        while (true)
        {
            const bool spaced = skipWhitespace();
            const char c = peek();
            if (c == '>' || c == '/') return;
            if (!spaced) fail("expected whitespace before attribute");

            std::string name = parseName();
            skipWhitespace();
            expect('=');
            skipWhitespace();
            const char quote = get();
            if (quote != '"' && quote != '\'') fail("expected quoted attribute value");

            std::string value;
            while (true)
            {
                const char v = get();
                if (v == quote) break;
                if (v == '<') fail("'<' in attribute value");
                if (v == '&') decodeReference(value);
                else value.push_back(v);
            }

            if (e.attr(name)) fail("duplicate attribute '" + name + "'");
            e.attributes.emplace_back(std::move(name), std::move(value));
        }
    }

    /**
     * @brief Parses an element's content up to its end tag, leaving "</" at the cursor.
     *
     * Text before the first child element goes into @ref Element::text; each
     * later run becomes a text node, so the content order is preserved.
     * Comments and processing instructions are skipped without splitting the
     * run they sit in.
     */
    void parseContent(Element& e)
    {
        std::string run;
        bool significant = false;

        auto flush = [&]
        {
            if (!significant && run.find('\n') != std::string::npos) run.clear();
            if (!run.empty())
            {
                if (e.children.empty()) e.text = std::move(run);
                else e.children.push_back(Element::textNode(run));
            }
            run.clear();
            significant = false;
        };

        while (true)
        {
            if (pos >= s.size()) fail("unterminated element <" + e.element + ">");

            if (startsWith("</"))
            {
                flush();
                return;
            }
            if (consumeLiteral("<!--"))
            {
                skipPast("-->", "unterminated comment");
                continue;
            }
            if (consumeLiteral("<![CDATA["))
            {
                const size_t end = s.find("]]>", pos);
                if (end == std::string_view::npos) fail("unterminated CDATA section");
                run.append(s.substr(pos, end - pos));
                significant = true;
                pos = end + 3;
                continue;
            }
            if (consumeLiteral("<?"))
            {
                skipPast("?>", "unterminated processing instruction");
                continue;
            }
            if (startsWith("<!")) fail("markup declarations are not supported");
            if (peek() == '<')
            {
                flush();
                e.children.push_back(parseElement());
                continue;
            }

            const char c = get();
            if (c == '&')
            {
                decodeReference(run);
                significant = true;
            }
            else
            {
                run.push_back(c);
                if (!isSpace(c)) significant = true;
            }
        }
    }

    /**
     * @brief Decodes an entity or character reference, cursor just past the '&'.
     *
     * Only the five predefined entities exist, since DOCTYPE is not supported.
     *
     * @throws std::runtime_error on an unterminated, unknown or out-of-range reference.
     */
    void decodeReference(std::string& out)
    {
        const size_t semi = s.find(';', pos);
        if (semi == std::string_view::npos || semi - pos > 10) fail("unterminated reference");
        const std::string_view ref = s.substr(pos, semi - pos);
        pos = semi + 1;

        if (ref == "lt")   { out.push_back('<');  return; }
        if (ref == "gt")   { out.push_back('>');  return; }
        if (ref == "amp")  { out.push_back('&');  return; }
        if (ref == "quot") { out.push_back('"');  return; }
        if (ref == "apos") { out.push_back('\''); return; }

        if (ref.size() < 2 || ref[0] != '#') fail("unknown entity '&" + std::string(ref) + ";'");
        const bool hex = ref[1] == 'x';
        const std::string_view digits = ref.substr(hex ? 2 : 1);
        uint32_t cp = 0;
        auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), cp, hex ? 16 : 10);
        if (digits.empty() || ec != std::errc() || ptr != digits.data() + digits.size())
            fail("bad character reference");
        if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            fail("character reference out of range");
        appendUtf8(out, cp);
    }
};

/**
 * @brief Parses XML text into an element tree.
 * @return The root element; @p text may go away immediately afterwards.
 * @throws std::runtime_error on malformed input, naming the byte offset.
 */
inline Element parse(std::string_view text)
{
    return XmlParser(text).parseDocument();
}

/**
 * @brief Reads a file and parses it as XML.
 *
 * The whole file is read into one buffer before parsing, as @ref utils::json::load does.
 *
 * @throws std::runtime_error if the file cannot be opened, ends early, or does
 *         not parse.
 */
inline Element load(const std::string& path)
{
    return parse(readFile(path, "utils::xml::load"));
}
}

#endif // XML_HPP
