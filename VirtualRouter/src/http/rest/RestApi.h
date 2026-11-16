/**
 * @file RestApi.h
 * @brief The router's REST endpoints; each request becomes a CLI or show call on a short-lived session.
 * @ingroup HTTP_REST
 */

/**
 * @defgroup HTTP_REST REST API
 * @ingroup HTTP
 * @brief The router's REST endpoints and the routing and console glue they run on.
 */

#ifndef REST_API_H
#define REST_API_H

#include <string>

#include "http/HttpMessage.h"
#include "http/rest/RestRouter.h"

namespace core { class Global; }

namespace rest
{
/**
 * @brief The REST endpoints, all under /v1 and all behind a bearer token.
 * @ingroup HTTP_REST
 *
 * - `GET /v1/show/{words...}`: a show command as JSON, or text with `Accept: text/plain`.
 * - `GET /v1/config`: the running configuration.
 * - `POST /v1/config`: config lines applied like a startup config; the lines the router refused come back with 422.
 * - `POST /v1/cli`: `{"command": "..."}` runs one command line.
 *
 * Each request runs on a short-lived non-interactive CLI session that is created, elevated with `enable` and destroyed
 * inside the request. Requests run on the thread that pumps the TCP stack, the same thread that owns the CLI, so the
 * Api takes no locks.
 *
 * @warning The bearer token is compared in constant time, but it travels in clear text: bind the server to loopback
 * or put it behind a TLS terminator.
 */
class Api
{
public:
    /**
     * @brief An API serving @p system's CLI and config.
     * @param system The router the endpoints act on; it must outlive the Api.
     * @param bearer The token every request must present; an empty one refuses every request.
     */
    Api(core::Global& system, std::string bearer);

    /**
     * @brief Authenticates one request and routes it to its endpoint; this is the handler to give http::Server.
     *
     * @param request The parsed request.
     * @return The endpoint's reply; 401 when the bearer token is missing or wrong, 404 or 405 when no route fits.
     */
    http::Response handle(const http::Request& request);

private:
    /// @brief What one command line did: whether the grammar accepted it, and the output it produced.
    struct Outcome
    {
        bool accepted = false;
        std::string output;
        std::string json; ///< The show document; "{}" when the command declared no structure.
        bool unavailable = false; ///< The command names a feature this router does not have.
    };

    /**
     * @brief Runs one command line on a fresh, enabled session and destroys the session afterwards.
     *
     * The text output has the CLI's leading line break removed. The show document is built only when asked for,
     * because it costs a second pass over the command's structure.
     *
     * @param line     Command line as typed at the privileged prompt.
     * @param wantJson Whether to capture the show document in the outcome.
     * @return Whether the grammar accepted the line, its text output, and the document ("{}" when none was asked for).
     */
    Outcome run(const std::string& line, bool wantJson);

    /**
     * @brief Checks the `Authorization: Bearer` header against the configured token.
     *
     * Every byte is compared whatever the first mismatch, so response timing does not reveal how much of a guess was right.
     *
     * @param request The request carrying the header.
     * @return True when the token matches; always false when no token is configured.
     */
    bool authorized(const http::Request& request) const;

    // ENDPOINTS

    /**
     * @brief `GET /v1/show/{words...}`: runs `show <words>` and returns its JSON document, or text for `Accept: text/plain`.
     *
     * When the command has no JSON structure the reply is `{"output": "..."}` instead.
     *
     * @param request The request, read for its Accept header.
     * @param match   The captured path words; each must be printable, without spaces and at most 64 bytes.
     * @return 200 with the output, or 400 for an invalid word or a command the grammar refused.
     */
    http::Response show(const http::Request& request, const Match& match);

    /**
     * @brief `GET /v1/config`: the running configuration, from `write terminal`.
     *
     * @param request The request, read for its Accept header.
     * @return 200 with `{"config": "..."}` or text, or 500 when the CLI refused `write terminal`.
     */
    http::Response readConfig(const http::Request& request, const Match&);

    /**
     * @brief `POST /v1/config`: applies the body's lines like a startup config.
     *
     * Lines the router refuses do not stop the rest from being applied; they are reported back.
     *
     * @param request The request; its body holds the config lines.
     * @return 200 with `{"ok": true, "failed": []}`, 422 with the refused lines in `failed`, or 400 for an empty body.
     */
    http::Response writeConfig(const http::Request& request, const Match&);

    /**
     * @brief `POST /v1/cli`: runs the single command line in the body's `{"command": "..."}`.
     *
     * @param request The request; its body is JSON with a string `command` of at most 1024 printable bytes.
     * @return 200 with `{"ok": <accepted>, "output": "..."}`, or 400 when the body or the line is invalid.
     */
    http::Response command(const http::Request& request, const Match&);

    core::Global& global;
    std::string token;
    Router router;
};
}

#endif // REST_API_H
