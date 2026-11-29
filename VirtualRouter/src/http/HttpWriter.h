/**
 * @file HttpWriter.h
 * @brief A Response as the bytes that go on the wire.
 * @ingroup HTTP
 */

#ifndef HTTP_WRITER_H
#define HTTP_WRITER_H

#include <string>

#include "http/HttpMessage.h"

namespace http
{
/**
 * @brief Writes @p response as an HTTP/1.1 message: status line, headers, blank line, body.
 *
 * Content-Length and Connection are always set here and replace any the response carries, so the framing cannot
 * disagree with the body. A line break inside a header name or value is written as a space, so a handler that echoes
 * client input cannot split the response.
 *
 * @param response  The reply to write.
 * @param keepAlive Whether to send `Connection: keep-alive` rather than `close`.
 * @param headOnly  For the reply to a HEAD request: Content-Length still states the body's size, but the body is left out.
 * @return The complete message.
 */
std::string serialize(const Response& response, bool keepAlive, bool headOnly = false);
}

#endif // HTTP_WRITER_H
