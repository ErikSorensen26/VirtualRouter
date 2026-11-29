/**
 * @file HttpMessage.hpp
 * @brief The request and response a handler sees, with no knowledge of sockets.
 * @ingroup HTTP
 */

#ifndef HTTP_MESSAGE_HPP
#define HTTP_MESSAGE_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace http
{
enum class Method : uint8_t
{
    GET,
    HEAD,
    POST,
    PUT,
    PATCH,
    DELETE,
    OPTIONS
};

struct Header
{
    std::string name;
    std::string value;
};

/// @brief The method's token as it appears on the request line.
std::string_view methodName(Method method) noexcept;

/// @brief The standard reason phrase for @p status, or an empty view for a code we never send.
std::string_view reasonPhrase(uint16_t status) noexcept;

/// @brief Decodes %XX escapes; a malformed escape is kept as written. '+' is not a space here.
std::string percentDecode(std::string_view text);

/// @brief True when the two names are equal, ignoring ASCII case.
bool equalsNoCase(std::string_view a, std::string_view b) noexcept;

struct Request
{
    Method method = Method::GET;
    std::string target; ///< As received: path plus optional query.
    std::string path;   ///< The target before '?', still percent-encoded.
    std::string query;  ///< The target after '?', still percent-encoded.
    std::vector<Header> headers;
    std::string body;
    bool keepAlive = true;

    /// @brief The first header named @p name (case-insensitive), or an empty view.
    std::string_view header(std::string_view name) const noexcept;
};

struct Response
{
    uint16_t status = 200;
    std::vector<Header> headers;
    std::string body;

    /// @brief Sets @p name to @p value, replacing any header already of that name.
    void set(std::string_view name, std::string_view value);

    /// @brief The first header named @p name (case-insensitive), or an empty view.
    std::string_view header(std::string_view name) const noexcept;

    static Response of(uint16_t status, std::string_view contentType, std::string body);
};
}

#endif // HTTP_MESSAGE_HPP
