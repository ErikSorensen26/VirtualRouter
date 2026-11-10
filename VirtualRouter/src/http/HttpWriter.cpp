// HttpWriter.cpp

#include "http/HttpWriter.h"

namespace http
{
namespace
{
// A header value must not carry a line break, or a handler could split the response.
void appendValue(std::string& out, std::string_view value)
{
    for (char c : value)
        out.push_back(c == '\r' || c == '\n' ? ' ' : c);
}
}

std::string serialize(const Response& response, bool keepAlive, bool headOnly)
{
    std::string out;
    out.reserve(128 + response.body.size());

    out += "HTTP/1.1 ";
    out += std::to_string(response.status);
    out += ' ';
    out += reasonPhrase(response.status);
    out += "\r\n";

    for (const Header& h : response.headers)
    {
        if (equalsNoCase(h.name, "Content-Length") || equalsNoCase(h.name, "Connection")) continue;
        appendValue(out, h.name);
        out += ": ";
        appendValue(out, h.value);
        out += "\r\n";
    }

    out += "Content-Length: ";
    out += std::to_string(response.body.size());
    out += "\r\nConnection: ";
    out += keepAlive ? "keep-alive" : "close";
    out += "\r\n\r\n";

    if (!headOnly) out += response.body;
    return out;
}
}
