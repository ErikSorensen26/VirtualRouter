// ShowJson.cpp

#include "ShowJson.h"

#include <algorithm>
#include <cctype>

namespace show
{
std::string jsonKeyOf(std::string_view text)
{
    std::string key;
    bool gap = false;
    for (const char c : text)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u))
        {
            if (gap && !key.empty()) key += '-';
            gap = false;
            key += static_cast<char>(std::tolower(u));
        }
        else
            gap = true;
    }
    return key;
}

JsonBuilder::JsonBuilder()
{
    rootNode.type = Type::OBJECT;
    open.push_back(&rootNode);
}

JsonBuilder::Node JsonBuilder::scalar(std::string_view text)
{
    Node n;
    n.text = std::string(text);
    n.type = Type::STRING;

    if (text == "true" || text == "false")
    {
        n.type = Type::BOOL;
        return n;
    }

    // A number has no sign other than '-', no leading zero before more digits, and at most one point.
    size_t i = text.starts_with('-') ? 1 : 0;
    const size_t digitsFrom = i;
    size_t points = 0;
    bool numeric = i < text.size() && text.size() < 16;
    for (; numeric && i < text.size(); ++i)
    {
        if (text[i] == '.') ++points;
        else if (!std::isdigit(static_cast<unsigned char>(text[i]))) numeric = false;
    }
    if (numeric && points <= 1 && text.back() != '.' && text[digitsFrom] != '.')
    {
        const bool leadingZero = text[digitsFrom] == '0' && text.size() > digitsFrom + 1 && text[digitsFrom + 1] != '.';
        if (!leadingZero) n.type = Type::NUMBER;
    }
    return n;
}

JsonBuilder::Node& JsonBuilder::add(std::string_view key, Node node)
{
    Node& parent = *open.back();
    if (parent.type == Type::ARRAY)
    {
        parent.members.emplace_back(std::string{}, std::move(node));
        return parent.members.back().second;
    }

    // A key used twice in one object becomes an array of its values.
    for (auto& [name, existing] : parent.members)
    {
        if (name != key) continue;
        if (existing.type != Type::ARRAY)
        {
            Node first = std::move(existing);
            existing = Node{};
            existing.type = Type::ARRAY;
            existing.members.emplace_back(std::string{}, std::move(first));
        }
        existing.members.emplace_back(std::string{}, std::move(node));
        return existing.members.back().second;
    }
    parent.members.emplace_back(std::string(key), std::move(node));
    return parent.members.back().second;
}

void JsonBuilder::beginObject(std::string_view key)
{
    Node n;
    n.type = Type::OBJECT;
    open.push_back(&add(key, std::move(n)));
}

void JsonBuilder::beginArray(std::string_view key)
{
    Node n;
    n.type = Type::ARRAY;
    open.push_back(&add(key, std::move(n)));
}

void JsonBuilder::end()
{
    if (open.size() > 1) open.pop_back();
}

void JsonBuilder::field(std::string_view key, std::string_view text)
{
    add(key, scalar(text));
}

void JsonBuilder::element(std::string_view text)
{
    add({}, scalar(text));
}

void JsonBuilder::line(std::string_view text)
{
    Node& parent = *open.back();
    if (parent.type == Type::ARRAY)
    {
        element(text);
        return;
    }
    for (auto& [name, existing] : parent.members)
        if (name == "lines" && existing.type == Type::ARRAY)
        {
            Node n;
            n.type = Type::STRING;
            n.text = std::string(text);
            existing.members.emplace_back(std::string{}, std::move(n));
            return;
        }

    Node lines;
    lines.type = Type::ARRAY;
    Node n;
    n.type = Type::STRING;
    n.text = std::string(text);
    lines.members.emplace_back(std::string{}, std::move(n));
    parent.members.emplace_back("lines", std::move(lines));
}

namespace
{
void quote(std::string& out, std::string_view text)
{
    out += '"';
    for (const char c : text)
    {
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                {
                    static const char* hex = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[(c >> 4) & 0xF];
                    out += hex[c & 0xF];
                }
                else
                    out += c;
        }
    }
    out += '"';
}
}

void JsonBuilder::write(const Node& node, std::string& out, bool pretty, size_t depth)
{
    const auto newline = [&](size_t d) {
        if (!pretty) return;
        out += '\n';
        out.append(d * 2, ' ');
    };

    switch (node.type)
    {
        case Type::STRING: quote(out, node.text); return;
        case Type::NUMBER:
        case Type::BOOL: out += node.text; return;
        case Type::NUL: out += "null"; return;
        case Type::OBJECT:
        case Type::ARRAY: break;
    }

    const bool object = node.type == Type::OBJECT;
    if (node.members.empty())
    {
        out += object ? "{}" : "[]";
        return;
    }

    out += object ? '{' : '[';
    bool first = true;
    for (const auto& [key, child] : node.members)
    {
        if (!first) out += ',';
        first = false;
        newline(depth + 1);
        if (object)
        {
            quote(out, key);
            out += pretty ? ": " : ":";
        }
        write(child, out, pretty, depth + 1);
    }
    newline(depth);
    out += object ? '}' : ']';
}

std::string JsonBuilder::str(bool pretty) const
{
    std::string out;
    write(rootNode, out, pretty, 0);
    return out;
}
}
