/**
 * @file RestRouter.h
 * @brief Maps a method and path pattern to a handler.
 * @ingroup HTTP_REST
 */

#ifndef REST_ROUTER_H
#define REST_ROUTER_H

#include "utils/Callback.hpp"
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "http/HttpMessage.h"

namespace rest
{
/**
 * @brief What a route's pattern captured from the request path.
 *
 * Every captured segment is percent-decoded, so a handler sees the text the client meant.
 */
struct Match
{
    std::vector<std::pair<std::string, std::string>> values; ///< From "{name}" segments, in pattern order.
    std::vector<std::string> tail;                           ///< The segments a trailing "*" matched; empty when it matched none.

    /**
     * @brief The value captured by the "{name}" segment called @p name.
     *
     * @param name Segment name without the braces.
     * @return The decoded value, or an empty view when the pattern has no such segment.
     */
    std::string_view get(std::string_view name) const noexcept;
};

/**
 * @brief Builds the error reply for a failed request.
 *
 * @param status HTTP status code, repeated in the body.
 * @param detail Human-readable reason.
 * @return A JSON reply `{"error": detail, "status": status}` with the given status.
 */
http::Response jsonError(uint16_t status, std::string_view detail);

/**
 * @brief Maps a method and a path pattern to a handler.
 * @ingroup HTTP_REST
 *
 * A pattern is "/" separated: a literal, "{name}" for one segment, or a final "*" for the rest. Routes are tried in the
 * order added and the first match wins. Not thread-safe; routes are added before the first dispatch.
 */
class Router
{
public:
    using Handler = utils::Callback<http::Response(const http::Request&, const Match&)>; ///< Answers one routed request.

    /**
     * @brief Registers a route.
     *
     * @param method  Method the route answers; HEAD is answered by the GET route on the same path.
     * @param pattern "/" separated: a literal segment, "{name}" for any one segment, or a final "*" for the rest of the path.
     * @param handler Called with the request and what the pattern captured.
     *                Its context must outlive the router.
     */
    void add(http::Method method, std::string_view pattern, Handler handler);

    /**
     * @brief Finds the route for a request and runs its handler.
     *
     * The first route that matches both path and method wins. A path that matches only under other methods is a
     * 405 with an Allow header listing them; OPTIONS on such a path is a 204 with the same Allow header. A path that
     * matches nothing is a 404.
     *
     * @param request The request to route.
     * @return The handler's reply, or a 404, 405 or 204.
     */
    http::Response dispatch(const http::Request& request) const;

private:
    /// @brief A registered route: method, pattern segments without the trailing "*" (that sets @c hasTail) and handler.
    struct Route
    {
        http::Method method;
        std::vector<std::string> segments;
        bool hasTail = false;
        Handler handler;
    };

    /**
     * @brief Tests one route against the decoded path segments.
     *
     * @param route The route to try.
     * @param path  Percent-decoded segments of the request path.
     * @param out   Replaced with the captures when the route matches; its contents are unspecified otherwise.
     * @return True when every literal segment matches and the segment count fits (exactly, or at least with a tail).
     */
    static bool match(const Route& route, const std::vector<std::string>& path, Match& out);

    std::vector<Route> routes;
};
}

#endif // REST_ROUTER_H
