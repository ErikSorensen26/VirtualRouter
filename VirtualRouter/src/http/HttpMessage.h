/**
 * @file HttpMessage.h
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
/**
 * @brief The request methods the parser accepts.
 *
 * Any other method on the wire is refused with 501 before a handler is involved, so a handler never needs a default case.
 */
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

/**
 * @brief One header field, with its name and value kept as received.
 *
 * Names are compared case-insensitively through equalsNoCase(); values are not trimmed or interpreted.
 */
struct Header
{
    std::string name;
    std::string value;
};

/**
 * @brief The method's token as it appears on the request line.
 *
 * @param method The method to name.
 * @return A view of a static string such as "GET", valid for the life of the program.
 */
std::string_view methodName(Method method) noexcept;

/**
 * @brief The standard reason phrase for a status code.
 *
 * Only the codes the server and the REST API send are known; any other code yields an empty view, which
 * serialize() writes as a status line with no phrase.
 *
 * @param status HTTP status code.
 * @return The phrase, such as "Not Found", or an empty view for an unknown code.
 */
std::string_view reasonPhrase(uint16_t status) noexcept;

/**
 * @brief Decodes %XX escapes in a path segment or query value.
 *
 * A malformed escape (a '%' not followed by two hex digits) is kept as written rather than rejected, so a bad URL
 * reaches the router as an unmatched path instead of an error. A '+' is left alone: it means a space only in form
 * bodies, which this server does not decode.
 *
 * @param text Percent-encoded text.
 * @return The decoded bytes, which need not be valid UTF-8.
 */
std::string percentDecode(std::string_view text);

/**
 * @brief Compares two strings ignoring ASCII case, the comparison HTTP header names use.
 *
 * @param a First string.
 * @param b Second string.
 * @return True when they have the same length and every byte matches ignoring ASCII case.
 */
bool equalsNoCase(std::string_view a, std::string_view b) noexcept;

/**
 * @brief A parsed request, as a handler sees it.
 *
 * Produced by Parser and handed to the Server's handler by const reference; it carries nothing about the
 * connection it arrived on. @c path and @c query are split from @c target but left percent-encoded, because only
 * the router knows which segments to decode.
 */
struct Request
{
    Method method = Method::GET;
    std::string target; ///< As received: path plus optional query.
    std::string path;   ///< The target before '?', still percent-encoded.
    std::string query;  ///< The target after '?', still percent-encoded.
    std::vector<Header> headers;
    std::string body;
    bool keepAlive = true; ///< Whether the connection stays open after the reply, from the HTTP version and Connection header.

    /**
     * @brief The value of the first header called @p name.
     *
     * @param name Header name, compared case-insensitively.
     * @return The value, or an empty view when the header is absent. A header present with an empty value looks the same.
     */
    std::string_view header(std::string_view name) const noexcept;
};

/**
 * @brief What a handler answers with.
 *
 * Only the status, headers and body are the handler's business: serialize() always adds Content-Length and Connection
 * itself, replacing any the handler set, so the body and the length cannot disagree.
 */
struct Response
{
    uint16_t status = 200;
    std::vector<Header> headers;
    std::string body;

    /**
     * @brief Sets a header, replacing any existing one of the same name.
     *
     * @param name  Header name, matched case-insensitively against existing headers.
     * @param value New value.
     */
    void set(std::string_view name, std::string_view value);

    /**
     * @brief The value of the first header called @p name.
     *
     * @param name Header name, compared case-insensitively.
     * @return The value, or an empty view when the header is absent.
     */
    std::string_view header(std::string_view name) const noexcept;

    /**
     * @brief A response with a body and the Content-Type that describes it.
     *
     * @param status      HTTP status code.
     * @param contentType Value for the Content-Type header, such as "application/json".
     * @param body        Response body, moved in.
     * @return The response, with no other headers set.
     */
    static Response of(uint16_t status, std::string_view contentType, std::string body);
};
}

#endif // HTTP_MESSAGE_HPP
