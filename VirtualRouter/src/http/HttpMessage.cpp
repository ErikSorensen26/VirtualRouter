// HttpMessage.cpp

#include "http/HttpMessage.h"

#include <utility>

namespace http
{
namespace
{
char lower(char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

int hexValue(char c) noexcept
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string_view find(const std::vector<Header>& headers, std::string_view name) noexcept
{
    for (const Header& h : headers)
        if (equalsNoCase(h.name, name)) return h.value;
    return {};
}
}

std::string_view methodName(Method method) noexcept
{
    switch (method)
    {
        case Method::GET:     return "GET";
        case Method::HEAD:    return "HEAD";
        case Method::POST:    return "POST";
        case Method::PUT:     return "PUT";
        case Method::PATCH:   return "PATCH";
        case Method::DELETE:  return "DELETE";
        case Method::OPTIONS: return "OPTIONS";
    }
    return {};
}

std::string_view reasonPhrase(uint16_t status) noexcept
{
    switch (status)
    {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 411: return "Length Required";
        case 413: return "Content Too Large";
        case 415: return "Unsupported Media Type";
        case 422: return "Unprocessable Content";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        case 505: return "HTTP Version Not Supported";
        default:  return {};
    }
}

std::string percentDecode(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '%' && i + 2 < text.size() &&hexValue(text[i + 1]) >= 0 && hexValue(text[i + 2]) >= 0)
        {
            out.push_back(static_cast<char>(hexValue(text[i + 1]) * 16 + hexValue(text[i + 2])));
            i += 2;
        }
        else
        {
            out.push_back(text[i]);
        }
    }
    return out;
}

bool equalsNoCase(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

std::string_view Request::header(std::string_view name) const noexcept
{
    return find(headers, name);
}

std::string_view Response::header(std::string_view name) const noexcept
{
    return find(headers, name);
}

void Response::set(std::string_view name, std::string_view value)
{
    for (Header& h : headers)
    {
        if (equalsNoCase(h.name, name))
        {
            h.value = value;
            return;
        }
    }
    headers.push_back(Header{std::string(name), std::string(value)});
}

Response Response::of(uint16_t status, std::string_view contentType, std::string body)
{
    Response r;
    r.status = status;
    r.set("Content-Type", contentType);
    r.body = std::move(body);
    return r;
}
}
