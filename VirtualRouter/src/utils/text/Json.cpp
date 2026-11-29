// Json.cpp

#include "utils/text/Json.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>

#include "utils/text/TextCursor.hpp"

namespace utils::json
{
void appendQuoted(std::string& out, std::string_view text)
{
    static constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (char c : text)
    {
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                {
                    out += "\\u00";
                    out.push_back(hex[(c >> 4) & 0xF]);
                    out.push_back(hex[c & 0xF]);
                }
                else out.push_back(c);
        }
    }
    out.push_back('"');
}

namespace
{
class JsonWriter
{
public:
    explicit JsonWriter(int spaces) : indent(spaces) {}

    void write(const JsonNode& n, int depth = 0)
    {
        switch (n.type)
        {
            case JsonNode::OBJECT:
            case JsonNode::ARRAY:
            {
                const bool obj = n.type == JsonNode::OBJECT;
                out.push_back(obj ? '{' : '[');
                for (size_t i = 0; i < n.children.size(); ++i)
                {
                    if (i) out.push_back(',');
                    newline(depth + 1);
                    if (obj)
                    {
                        appendQuoted(out, n.children[i].name);
                        out += indent < 0 ? ":" : ": ";
                    }
                    write(n.children[i], depth + 1);
                }
                if (!n.children.empty()) newline(depth);
                out.push_back(obj ? '}' : ']');
                break;
            }
            case JsonNode::STRING: appendQuoted(out, n.strValue); break;
            case JsonNode::NUMBER: writeNumber(n.numValue); break;
            case JsonNode::BOOL:   out += n.boolValue ? "true" : "false"; break;
            case JsonNode::NILL:   out += "null"; break;
        }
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

    void writeNumber(double d)
    {
        if (!std::isfinite(d)) { out += "null"; return; }
        char buf[32];
        std::to_chars_result r;
        if (d == std::trunc(d) && std::fabs(d) <= 9007199254740992.0)
            r = std::to_chars(buf, buf + sizeof buf, static_cast<int64_t>(d));
        else
            r = std::to_chars(buf, buf + sizeof buf, d);
        out.append(buf, r.ptr);
    }
};

class JsonParser : TextCursor
{
public:
    explicit JsonParser(std::string_view text) : TextCursor(text, "json") {}

    JsonNode parseDocument()
    {
        skipWhitespace();
        JsonNode root = parseValue();
        skipWhitespace();
        if (pos != s.size()) fail("trailing data after JSON value");
        return root;
    }

private:
    JsonNode parseValue()
    {
        skipWhitespace();
        JsonNode n;
        switch (peek())
        {
            case '{':
            {
                parseObjectInto(n);
                break;
            }
            case '[':
            {
                parseArrayInto(n);
                break;
            }
            case '"':
            {
                n.type = JsonNode::STRING;
                n.strValue = parseStringLiteral();
                break;
            }
            case 't' :
            {
                if (!consumeLiteral("true")) fail("bad literal");
                n.type = JsonNode::BOOL;
                n.boolValue = true;
                break;
            }
            case 'f':
            {
                if (!consumeLiteral("false")) fail("bad literal");
                n.type = JsonNode::BOOL;
                n.boolValue = false;
                break;
            }
            case 'n':
            {
                if (!consumeLiteral("null")) fail("bad literal");
                n.type = JsonNode::NILL;
                break;
            }
            default:
            {
                n.type = JsonNode::NUMBER;
                n.numValue = parseNumberLiteral();
                break;
            }
        }
        return n;
    }

    void parseObjectInto(JsonNode& n)
    {
        n.type = JsonNode::OBJECT;
        expect('{');
        skipWhitespace();
        if (peek() == '}')
        {
            ++pos;
            return;
        }
        while (true)
        {
            skipWhitespace();
            if (peek() != '"') fail("expected string key");
            std::string key = parseStringLiteral();
            skipWhitespace();
            expect(':');
            JsonNode child = parseValue();
            child.name = std::move(key);
            n.children.push_back(std::move(child));
            skipWhitespace();
            char c = get();
            if (c == ',') continue;
            if (c == '}') break;
            fail("expected ',' or '}'");
        }
    }

    void parseArrayInto(JsonNode& n)
    {
        n.type = JsonNode::ARRAY;
        expect('[');
        skipWhitespace();
        if (peek() == ']')
        {
            ++pos;
            return;
        }
        while (true)
        {
            JsonNode child = parseValue();
            n.children.push_back(std::move(child));
            skipWhitespace();
            char c = get();
            if (c == ',') continue;
            if (c == ']') break;
            fail("expected ',' or ']'");
        }
    }

    uint32_t parseHex4()
    {
        if (pos + 4 > s.size()) fail("truncated \\u escape");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
        {
            char c = s[pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }

    std::string parseStringLiteral()
    {
        expect('"');
        std::string out;
        while (true)
        {
            char c = get();
            if (c == '"') break;
            if (c == '\\')
            {
                char e = get();
                switch (e)
                {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u':
                    {
                        uint32_t cp = parseHex4();
                        if (cp >= 0xD800 && cp <= 0xDBFF)
                        {
                            if (pos + 1 < s.size() && s[pos] == '\\' && s[pos + 1] == 'u')
                            {
                                pos += 2;
                                uint32_t low = parseHex4();
                                if (low >= 0xDC00 && low <= 0xDFFF)
                                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xDC00);
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: fail("bad escape sequence");
                }
            }
            else
            {
                out.push_back(c);
            }
        }
        return out;
    }

    double parseNumberLiteral()
    {
        size_t start = pos;
        if (peek() == '-') ++pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        if (peek() == '.')
        {
            ++pos; while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        if (peek() == 'e' || peek() == 'E')
        {
            ++pos;
            if (peek() == '+' || peek() == '-') ++pos;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        if (pos == start) fail("invalid number");
        double d = 0.0;
        auto [ptr, ec] = std::from_chars(s.data() + start, s.data() + pos, d);
        (void)ptr;
        if (ec != std::errc()) fail("invalid number");
        return d;
    }
};
}

std::string JsonNode::dump(int indent) const
{
    JsonWriter w(indent);
    w.write(*this);
    return w.take();
}

JsonNode parse(std::string_view text)
{
    return JsonParser(text).parseDocument();
}

JsonNode load(const std::string& path)
{
    return parse(readFile(path, "utils::json::load"));
}
}
