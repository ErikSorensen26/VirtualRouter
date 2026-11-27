// RestRouter.cpp

#include "http/rest/RestRouter.h"

#include "utils/text/Json.hpp"

namespace rest
{
namespace
{
std::vector<std::string> split(std::string_view path)
{
    std::vector<std::string> out;
    while (!path.empty())
    {
        if (path.front() == '/')
        {
            path.remove_prefix(1);
            continue;
        }
        const size_t slash = path.find('/');
        out.push_back(std::string(path.substr(0, slash)));
        if (slash == std::string_view::npos) break;
        path.remove_prefix(slash);
    }
    return out;
}
}

std::string_view Match::get(std::string_view name) const noexcept
{
    for (const auto& [key, value] : values)
        if (key == name) return value;
    return {};
}

http::Response jsonError(uint16_t status, std::string_view detail)
{
    utils::json::JsonNode body = utils::json::JsonNode::object();
    body.set("error", detail);
    body.set("status", status);
    return http::Response::of(status, "application/json", body.dump() + "\n");
}

void Router::add(http::Method method, std::string_view pattern, Handler handler)
{
    Route route{method, split(pattern), false, std::move(handler)};
    if (!route.segments.empty() && route.segments.back() == "*")
    {
        route.hasTail = true;
        route.segments.pop_back();
    }
    routes.push_back(std::move(route));
}

bool Router::match(const Route& route, const std::vector<std::string>& path, Match& out)
{
    if (path.size() < route.segments.size()) return false;
    if (!route.hasTail && path.size() != route.segments.size()) return false;

    out = Match{};
    for (size_t i = 0; i < route.segments.size(); ++i)
    {
        const std::string& want = route.segments[i];
        if (want.size() > 2 && want.front() == '{' && want.back() == '}')
            out.values.emplace_back(want.substr(1, want.size() - 2), path[i]);
        else if (want != path[i])
            return false;
    }
    for (size_t i = route.segments.size(); i < path.size(); ++i)
        out.tail.push_back(path[i]);
    return true;
}

http::Response Router::dispatch(const http::Request& request) const
{
    std::vector<std::string> path = split(request.path);
    for (std::string& segment : path) segment = http::percentDecode(segment);

    std::vector<std::string_view> allowed;
    for (const Route& route : routes)
    {
        Match candidate;
        if (!match(route, path, candidate)) continue;
        // A HEAD request is answered by the GET handler; the server drops the body.
        const bool serves = route.method == request.method
            || (request.method == http::Method::HEAD && route.method == http::Method::GET);
        if (serves) return route.handler(request, candidate);
        allowed.push_back(http::methodName(route.method));
    }

    if (allowed.empty()) return jsonError(404, "no such resource");

    std::string list;
    for (std::string_view method : allowed)
    {
        if (!list.empty()) list += ", ";
        list += method;
    }
    list += ", OPTIONS";

    if (request.method == http::Method::OPTIONS)
    {
        http::Response response;
        response.status = 204;
        response.set("Allow", list);
        return response;
    }

    http::Response response = jsonError(405, "method not allowed");
    response.set("Allow", list);
    return response;
}
}
