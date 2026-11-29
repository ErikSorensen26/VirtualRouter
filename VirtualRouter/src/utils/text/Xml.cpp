// Xml.cpp

#include "utils/text/Xml.hpp"

#include <charconv>

#include "utils/text/TextCursor.hpp"

namespace utils::xml
{
namespace
{
class XmlWriter
{
public:
    explicit XmlWriter(int spaces) : indent(spaces) {}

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

    std::string take() { return std::move(out); }

private:
    int indent;
    std::string out;

    void newline(int depth)
    {
        if (indent < 0) return;
        out.push_back('\n');
        out.append(static_cast<size_t>(depth) * static_cast<size_t>(indent), ' ');
    }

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

class XmlParser : TextCursor
{
public:
    explicit XmlParser(std::string_view text) : TextCursor(text, "xml") {}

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
    void skipPast(std::string_view term, const char* what)
    {
        const size_t at = s.find(term, pos);
        if (at == std::string_view::npos) fail(what);
        pos = at + term.size();
    }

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

    static bool isNameStart(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':' ||
               static_cast<unsigned char>(c) >= 0x80;
    }

    static bool isNameChar(char c)
    {
        return isNameStart(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
    }

    std::string parseName()
    {
        if (!isNameStart(peek())) fail("expected a name");
        const size_t start = pos;
        while (pos < s.size() && isNameChar(s[pos])) ++pos;
        return std::string(s.substr(start, pos - start));
    }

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
}

std::string Element::dump(int indent) const
{
    XmlWriter w(indent);
    w.write(*this);
    return w.take();
}

Element parse(std::string_view text)
{
    return XmlParser(text).parseDocument();
}

Element load(const std::string& path)
{
    return parse(readFile(path, "utils::xml::load"));
}
}
