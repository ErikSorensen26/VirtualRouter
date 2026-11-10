// HttpParser.cpp

#include "http/HttpParser.h"

#include <utility>

namespace http
{
namespace
{
constexpr std::string_view CRLF = "\r\n";

bool isTokenChar(char c) noexcept
{
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
    switch (c)
    {
        case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
        case '+': case '-': case '.': case '^': case '_': case '`': case '|': case '~':
            return true;
        default:
            return false;
    }
}

bool isToken(std::string_view s) noexcept
{
    if (s.empty()) return false;
    for (char c : s)
        if (!isTokenChar(c)) return false;
    return true;
}

bool isBlank(char c) noexcept { return c == ' ' || c == '\t'; }

std::string_view trim(std::string_view s) noexcept
{
    while (!s.empty() && isBlank(s.front())) s.remove_prefix(1);
    while (!s.empty() && isBlank(s.back())) s.remove_suffix(1);
    return s;
}

// A header value may hold tab but no other control character.
bool validValue(std::string_view s) noexcept
{
    for (char c : s)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if ((u < 0x20 && u != '\t') || u == 0x7F) return false;
    }
    return true;
}

bool validTarget(std::string_view s) noexcept
{
    for (char c : s)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u <= 0x20 || u == 0x7F) return false;
    }
    return true;
}

bool parseMethod(std::string_view token, Method& out) noexcept
{
    for (Method m : {Method::GET, Method::HEAD, Method::POST, Method::PUT, Method::PATCH, Method::DELETE, Method::OPTIONS})
    {
        if (methodName(m) == token)
        {
            out = m;
            return true;
        }
    }
    return false;
}

bool hasToken(std::string_view list, std::string_view wanted) noexcept
{
    while (!list.empty())
    {
        const size_t comma = list.find(',');
        const std::string_view item = trim(list.substr(0, comma));
        if (equalsNoCase(item, wanted)) return true;
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
    return false;
}
}

Parser::State Parser::feed(std::string_view bytes)
{
    if (current == State::ERROR) return current;
    buf.append(bytes);
    if (current == State::COMPLETE) return current; // The next request waits behind the unread one.
    current = advance();
    return current;
}

Request Parser::take()
{
    Request out = std::move(req);
    buf.erase(0, headLen + bodyLen);
    req = Request{};
    haveHead = false;
    headLen = 0;
    bodyLen = 0;
    current = State::NEED_MORE;
    current = advance();
    return out;
}

bool Parser::reject(uint16_t status) noexcept
{
    error = status;
    current = State::ERROR;
    return false;
}

Parser::State Parser::advance()
{
    if (!haveHead)
    {
        // A server ignores empty lines ahead of a request line.
        size_t skip = 0;
        while (buf.compare(skip, 2, CRLF) == 0) skip += 2;
        if (skip) buf.erase(0, skip);

        const size_t end = buf.find("\r\n\r\n");
        if (end == std::string::npos)
        {
            if (buf.size() <= limits.maxHeadBytes) return State::NEED_MORE;
            reject(431);
            return State::ERROR;
        }
        if (end + 4 > limits.maxHeadBytes)
        {
            reject(431);
            return State::ERROR;
        }

        if (!parseHead(std::string_view(buf).substr(0, end))) return State::ERROR;
        headLen = end + 4;
        haveHead = true;
    }

    if (buf.size() - headLen < bodyLen) return State::NEED_MORE;

    req.body.assign(buf, headLen, bodyLen);
    return State::COMPLETE;
}

bool Parser::parseHead(std::string_view head)
{
    req = Request{};
    bodyLen = 0;

    const size_t lineEnd = head.find(CRLF);
    const std::string_view line = head.substr(0, lineEnd);

    // METHOD SP target SP version, exactly.
    const size_t sp1 = line.find(' ');
    const size_t sp2 = sp1 == std::string_view::npos ? sp1 : line.find(' ', sp1 + 1);
    if (sp1 == std::string_view::npos || sp2 == std::string_view::npos || line.find(' ', sp2 + 1) != std::string_view::npos)
        return reject(400);

    const std::string_view methodToken = line.substr(0, sp1);
    const std::string_view target = line.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::string_view version = line.substr(sp2 + 1);

    if (!isToken(methodToken)) return reject(400);
    if (!parseMethod(methodToken, req.method)) return reject(501);

    const bool asterisk = target == "*" && req.method == Method::OPTIONS;
    if (target.empty() || !validTarget(target) || (target.front() != '/' && !asterisk))
        return reject(400);

    bool http11 = false;
    if (version == "HTTP/1.1") http11 = true;
    else if (version == "HTTP/1.0") http11 = false;
    else return reject(version.starts_with("HTTP/") ? 505 : 400);

    req.target = std::string(target);
    const size_t q = target.find('?');
    req.path = std::string(target.substr(0, q));
    if (q != std::string_view::npos) req.query = std::string(target.substr(q + 1));

    // Header lines.
    size_t pos = lineEnd == std::string_view::npos ? head.size() : lineEnd + 2;
    bool sawHost = false;
    bool sawLength = false;
    size_t declared = 0;

    while (pos < head.size())
    {
        const size_t next = head.find(CRLF, pos);
        const std::string_view header = head.substr(pos, next == std::string_view::npos ? std::string_view::npos : next - pos);
        pos = next == std::string_view::npos ? head.size() : next + 2;

        if (req.headers.size() >= limits.maxHeaders) return reject(431);
        if (header.empty() || isBlank(header.front())) return reject(400); // No obsolete line folding.

        const size_t colon = header.find(':');
        if (colon == std::string_view::npos || colon == 0) return reject(400);

        const std::string_view name = header.substr(0, colon);
        const std::string_view value = trim(header.substr(colon + 1));
        if (!isToken(name) || !validValue(value)) return reject(400);

        if (equalsNoCase(name, "Host")) sawHost = true;
        else if (equalsNoCase(name, "Transfer-Encoding")) return reject(501);
        else if (equalsNoCase(name, "Content-Length"))
        {
            if (value.empty() || value.size() > 18) return reject(400);
            size_t n = 0;
            for (char c : value)
            {
                if (c < '0' || c > '9') return reject(400);
                n = n * 10 + static_cast<size_t>(c - '0');
            }
            if (sawLength && n != declared) return reject(400); // Conflicting lengths.
            sawLength = true;
            declared = n;
        }

        req.headers.push_back(Header{std::string(name), std::string(value)});
    }

    if (http11 && !sawHost) return reject(400);
    if (declared > limits.maxBodyBytes) return reject(413);
    bodyLen = declared;

    const std::string_view connection = req.header("Connection");
    if (hasToken(connection, "close")) req.keepAlive = false;
    else if (hasToken(connection, "keep-alive")) req.keepAlive = true;
    else req.keepAlive = http11;

    return true;
}
}
