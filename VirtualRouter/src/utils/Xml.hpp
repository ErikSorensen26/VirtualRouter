/**
 * @file Xml.hpp
 * @brief A small recursive-descent XML reader, with a builder and writer.
 * @ingroup UTILS
 *
 * The XML counterpart to Json.hpp: text goes in, a @ref utils::xml::Element tree
 * comes out. Trees can also be built in code through @ref utils::xml::Element::make,
 * @ref utils::xml::Element::setAttr and @ref utils::xml::Element::push, and
 * written back to text with @ref utils::xml::Element::dump.
 *
 * ## Ownership
 * As with JsonNode, an element owns its children by value and copies every
 * string it parses, so the tree outlives the text it came from.
 *
 * ## Content order
 * An element's content is its @ref utils::xml::Element::text followed by its
 * @ref utils::xml::Element::children, always in that order. The parser puts the
 * text before the first child element into @c text and every later run of text
 * into a text node among the children, so mixed content such as
 * `<row>Up <field ref="a"/> of <field ref="b"/></row>` keeps its interleaving.
 * A text-only element therefore lands entirely in @c text, with no children.
 *
 * ## Whitespace
 * A run of text that is only whitespace and contains a line break is treated as
 * indentation and dropped. Whitespace-only runs without a line break are kept,
 * so the single space in `<a/> <b/>` survives. Anything else is kept verbatim;
 * wrap text in CDATA to force it through untouched.
 *
 * ## Errors
 * Anything malformed throws @c std::runtime_error naming the byte offset. There
 * is no partially built tree: a document either parses completely or the call
 * throws.
 *
 * Known deviations from the spec:
 * - DOCTYPE and other markup declarations are rejected rather than parsed, so
 *   only the five predefined entities and numeric references exist.
 * - Attribute values are not whitespace-normalised; a literal tab or newline in
 *   one is kept as is.
 * - Namespaces are not resolved; a prefixed name like `a:b` is just a name.
 * - Encoding declarations are ignored; the text is taken to be UTF-8.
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
 *
 * A node with an empty @ref element is a text node: only its @ref text is
 * meaningful. Every other node is an element, whose content is @ref text
 * followed by @ref children (see the file header for why both exist).
 */
struct Element
{
    std::string element;                                         ///< Tag name; empty for a text node.
    std::vector<std::pair<std::string, std::string>> attributes; ///< Name/value pairs in document order.
    std::string text;                                            ///< Decoded text; leading content on an element.
    std::vector<Element> children;                               ///< Child elements and later text runs, in order.

    /// @brief True when this node is a run of text rather than an element.
    bool isText() const { return element.empty(); }

    /// @brief Number of children; leading @ref text is not counted.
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

    /// @brief The i-th child, by position. @throws std::out_of_range when @p i is past the last child.
    const Element& operator[](size_t i) const
    {
        return children.at(i);
    }

    /// @brief Iteration over children, in document order.
    std::vector<Element>::const_iterator begin() const { return children.begin(); }
    /// @brief End of the child range. @see begin
    std::vector<Element>::const_iterator end() const { return children.end(); }

    /// @brief Mutable iteration over children, in document order.
    std::vector<Element>::iterator begin() { return children.begin(); }
    /// @brief End of the mutable child range. @see begin()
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

    /// @brief An empty element named @p tag, to be filled with @ref setAttr, @ref setText and @ref push.
    static Element make(std::string_view tag) { Element e; e.element = tag; return e; }
    /// @brief A text node holding a copy of @p v, for interleaving text with elements.
    static Element textNode(std::string_view v) { Element e; e.text = v; return e; }

    /// @brief Sets attribute @p name to @p value, replacing an existing one or appending.
    Element& setAttr(std::string_view name, std::string_view value) &
    {
        for (auto& [k, v] : attributes)
            if (k == name) { v = value; return *this; }
        attributes.emplace_back(name, value);
        return *this;
    }

    /// @brief Rvalue overload of @ref setAttr so a chain on a temporary moves instead of copying.
    Element&& setAttr(std::string_view name, std::string_view value) && { setAttr(name, value); return std::move(*this); }

    /// @brief Sets the leading text, written before any children.
    Element& setText(std::string_view txt) & { text = txt; return *this; }

    /// @brief Rvalue overload of @ref setText so a chain on a temporary moves instead of copying.
    Element&& setText(std::string_view txt) && { setText(txt); return std::move(*this); }

    /// @brief Appends @p child, an element or a @ref textNode, as the last child.
    Element& push(Element child) & { children.push_back(std::move(child)); return *this; }

    /// @brief Rvalue overload of @ref push so a chain on a temporary moves instead of copying.
    Element&& push(Element child) && { children.push_back(std::move(child)); return std::move(*this); }

    /**
     * @brief Serializes this element to XML text, without an XML declaration.
     * @param indent Spaces per level; negative writes everything on one line.
     *        Elements holding text are always written inline, since indenting
     *        them would change their content.
     */
    std::string dump(int indent = -1) const;
};

/// @brief Serializes an @ref Element tree; used through @ref Element::dump.
class XmlWriter
{
public:
    /// @param spaces Spaces per level; negative means compact.
    explicit XmlWriter(int spaces) : indent(spaces) {}

    /// @brief Appends @p n to the output, recursing into children.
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

    /// @brief The text written so far.
    std::string take() { return std::move(out); }

private:
    int indent;      ///< Spaces per level, or negative for compact output.
    std::string out; ///< Accumulated text.

    /// @brief Breaks the line and indents to @p depth; no-op in compact mode.
    void newline(int depth)
    {
        if (indent < 0) return;
        out.push_back('\n');
        out.append(static_cast<size_t>(depth) * static_cast<size_t>(indent), ' ');
    }

    /// @brief Escapes markup characters; in an attribute also quotes and line breaks, which a reader would normalise.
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
 *
 * One instance parses one document and is discarded; callers normally go
 * through @ref parse or @ref load. Nesting is carried by the C++ call stack.
 *
 * The text is borrowed, not copied, and must outlive the parse. Parsed strings
 * are copied out into their nodes, so the resulting tree does not.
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
    /// @brief Advances past the next @p term, failing with @p what if it never appears.
    void skipPast(std::string_view term, const char* what)
    {
        const size_t at = s.find(term, pos);
        if (at == std::string_view::npos) fail(what);
        pos = at + term.size();
    }

    /// @brief Skips whitespace, comments and processing instructions outside the root element.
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

    /// @brief Bytes at or above 0x80 are accepted as name characters, so UTF-8 names pass through.
    static bool isNameStart(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':' ||
               static_cast<unsigned char>(c) >= 0x80;
    }

    /// @copydoc isNameStart
    static bool isNameChar(char c)
    {
        return isNameStart(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
    }

    /// @brief Parses a tag or attribute name. @throws std::runtime_error when none is present.
    std::string parseName()
    {
        if (!isNameStart(peek())) fail("expected a name");
        const size_t start = pos;
        while (pos < s.size() && isNameChar(s[pos])) ++pos;
        return std::string(s.substr(start, pos - start));
    }

    /**
     * @brief Parses one element, from its '<' through its end tag or '/>'.
     * @throws std::runtime_error on a malformed tag, bad content, or an end tag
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

    /// @brief Parses attributes up to, not including, the tag's closing '>' or '/>'.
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
