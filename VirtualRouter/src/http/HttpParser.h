/**
 * @file HttpParser.h
 * @brief An incremental HTTP/1.x request parser; bytes go in, one Request at a time comes out.
 * @ingroup HTTP
 */

#ifndef HTTP_PARSER_H
#define HTTP_PARSER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "http/HttpMessage.h"

namespace http
{
/**
 * @brief The sizes past which the parser refuses a request.
 *
 * The defaults suit the REST API: config uploads are the largest bodies, and no client sends more than a few headers.
 */
struct ParserLimits
{
    size_t maxHeadBytes = 16 * 1024;   ///< Request line and headers together; past it the answer is 431.
    size_t maxHeaders = 100;           ///< Header fields; past it the answer is 431.
    size_t maxBodyBytes = 1024 * 1024; ///< Declared Content-Length; past it the answer is 413 before the body is read.
};

/**
 * @brief Parses requests off a byte stream, one at a time.
 * @ingroup HTTP
 *
 * The caller feeds whatever bytes arrive and reads the state: NEED_MORE until a whole request is buffered, then
 * COMPLETE until take() hands it over. Bytes after one request stay buffered, so pipelined requests come out in order.
 * Chunked request bodies are refused with 501, and a request with conflicting Content-Length headers with 400.
 *
 * A parse error is final. The owner answers with errorStatus() and closes the connection, since the stream can no
 * longer be framed. One Parser serves one connection and is not thread-safe.
 */
class Parser
{
public:
    /// @brief Where the parser stands after the bytes fed so far.
    enum class State : uint8_t
    {
        NEED_MORE, ///< The request is not all here yet.
        COMPLETE,  ///< A request is ready for take().
        ERROR      ///< The stream is not valid HTTP; errorStatus() says how to answer.
    };

    using Limits = ParserLimits;

    /// @brief Creates a parser that refuses requests past @p bounds.
    explicit Parser(Limits bounds = {}) : limits(bounds) {}

    /**
     * @brief Appends @p bytes to the buffer and parses as far as they allow.
     *
     * Feeding after ERROR is harmless and changes nothing.
     *
     * @param bytes Raw bytes from the connection, of any length and split anywhere.
     * @return The state after parsing.
     */
    State feed(std::string_view bytes);

    State state() const noexcept { return current; }

    /**
     * @brief Moves the finished request out and parses the bytes behind it.
     *
     * Afterwards state() describes the next request, which may already be COMPLETE when requests were pipelined.
     *
     * @pre state() is COMPLETE.
     * @return The request, moved out of the parser.
     */
    Request take();

    /// @brief The status to answer with once the state is ERROR: 400, 413, 431, 501 or 505.
    uint16_t errorStatus() const noexcept { return error; }

    /// @brief Bytes held that have not been returned as a request, including a partly received one.
    size_t buffered() const noexcept { return buf.size(); }

private:
    State advance();
    bool reject(uint16_t status) noexcept; ///< Records the error and returns false.
    bool parseHead(std::string_view head);

    Limits limits;
    std::string buf;
    State current = State::NEED_MORE;
    uint16_t error = 0;

    bool haveHead = false; ///< The head is parsed and the body is still arriving.
    Request req;
    size_t headLen = 0;
    size_t bodyLen = 0;
};
}

#endif // HTTP_PARSER_H
