// RestApi.cpp

#include "http/rest/RestApi.h"

#include <exception>
#include <string_view>
#include <utility>
#include <vector>

#include "cli/session/CliEngine.h"
#include "cli/session/CliSession.h"
#include "cli/session/ConfigLoader.h"
#include "core/Global.h"
#include "registry/show/output/Json.h"
#include "http/rest/RestConsole.hpp"
#include "utils/text/Json.hpp"

namespace rest
{
namespace
{
using utils::json::JsonNode;

constexpr size_t MAX_LINE = 1024;
constexpr size_t MAX_WORD = 64;
constexpr std::string_view NO_STRUCTURE = "{}";

http::Response json(uint16_t status, const JsonNode& node)
{
    return http::Response::of(status, "application/json", node.dump() + "\n");
}

http::Response refused(uint16_t status, std::string output)
{
    JsonNode body = JsonNode::object();
    body.set("error", "command not accepted");
    body.set("status", status);
    body.set("output", output);
    return json(status, body);
}

// A word or a whole line is typed text: no control characters, and a word no whitespace.
bool printable(std::string_view text, bool allowSpace)
{
    for (char c : text)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7F) return false;
        if (u == ' ' && !allowSpace) return false;
    }
    return true;
}

bool prefersText(const http::Request& request)
{
    std::string accept(request.header("Accept"));
    for (char& c : accept)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return accept.find("text/plain") != std::string::npos;
}

// Destroys the session however the request ends.
struct SessionGuard
{
    cli::CliEngine& engine;
    cli::CliSession* session;
    ~SessionGuard() { engine.destroySession(session); }
};
}

Api::Api(core::Global& system, std::string bearer)
    : global(system), token(std::move(bearer))
{
    using http::Method;
    router.add(Method::GET, "/v1/show/*", [this](const http::Request& r, const Match& m) { return show(r, m); });
    router.add(Method::GET, "/v1/config", [this](const http::Request& r, const Match& m) { return readConfig(r, m); });
    router.add(Method::POST, "/v1/config", [this](const http::Request& r, const Match& m) { return writeConfig(r, m); });
    router.add(Method::POST, "/v1/cli", [this](const http::Request& r, const Match& m) { return command(r, m); });
}

http::Response Api::handle(const http::Request& request)
{
    if (!authorized(request))
    {
        http::Response response = jsonError(401, "missing or invalid bearer token");
        response.set("WWW-Authenticate", "Bearer");
        return response;
    }
    return router.dispatch(request);
}

bool Api::authorized(const http::Request& request) const
{
    if (token.empty()) return false;

    constexpr std::string_view scheme = "Bearer ";
    const std::string_view header = request.header("Authorization");
    if (header.size() <= scheme.size() || !http::equalsNoCase(header.substr(0, scheme.size()), scheme)) return false;

    // Compare every byte whatever the first mismatch, so timing does not reveal how much of a guess was right.
    const std::string_view given = header.substr(scheme.size());
    unsigned diff = static_cast<unsigned>(given.size() ^ token.size());
    for (size_t i = 0; i < given.size(); ++i)
        diff |= static_cast<unsigned>(static_cast<unsigned char>(given[i]) ^ static_cast<unsigned char>(token[i % token.size()]));
    return diff == 0;
}

Api::Outcome Api::run(const std::string& line, bool wantJson)
{
    cli::CliEngine& engine = *global.engine;
    RestConsole console;
    SessionGuard guard{engine, engine.createHeadlessSession(console)};
    cli::CliSession& session = *guard.session;

    session.run("enable");
    console.take();

    show::JsonBuilder document;
    if (wantJson) session.showJson = &document;

    Outcome out;
    out.accepted = session.run(line);
    session.showJson = nullptr;
    out.output = console.take();
    out.unavailable = session.showUnavailable;

    // The CLI opens its output with a line break meant to leave the prompt line.
    out.output.erase(0, out.output.find_first_not_of('\n'));
    out.json = wantJson ? document.str(false) : std::string(NO_STRUCTURE);
    return out;
}

http::Response Api::show(const http::Request& request, const Match& match)
{
    if (match.tail.empty()) return jsonError(400, "no show command given");

    std::string line = "show";
    for (const std::string& word : match.tail)
    {
        if (word.empty() || word.size() > MAX_WORD || !printable(word, false)) return jsonError(400, "invalid word in command");
        line += ' ';
        line += word;
    }

    const bool text = prefersText(request);
    const Outcome out = run(line, !text);
    if (!out.accepted) return refused(400, out.output);
    if (out.unavailable) return jsonError(501, "that feature is not available on this router");

    if (text) return http::Response::of(200, "text/plain; charset=utf-8", out.output);
    // A format that refuses with a "% ..." line records it as the document's only member, "error".
    if (out.json.starts_with("{\"error\":")) return http::Response::of(501, "application/json", out.json + "\n");
    if (out.json != NO_STRUCTURE) return http::Response::of(200, "application/json", out.json + "\n");

    // Nothing printed and nothing structured: the show has nothing to report, which is an empty document.
    if (out.output.empty()) return http::Response::of(200, "application/json", "{}\n");

    JsonNode body = JsonNode::object();
    body.set("output", out.output);
    return json(200, body);
}

http::Response Api::readConfig(const http::Request& request, const Match&)
{
    // `write terminal` is the bound action that prints the running configuration.
    const Outcome out = run("write terminal", false);
    if (!out.accepted) return refused(500, out.output);

    if (prefersText(request)) return http::Response::of(200, "text/plain; charset=utf-8", out.output);

    JsonNode body = JsonNode::object();
    body.set("config", out.output);
    return json(200, body);
}

http::Response Api::writeConfig(const http::Request& request, const Match&)
{
    if (request.body.empty()) return jsonError(400, "the body must hold config lines");

    cli::ConfigLoader loader(*global.engine);
    std::vector<std::string> failed;
    const bool ok = loader.loadTextCollecting(request.body, failed);

    JsonNode lines = JsonNode::array();
    for (const std::string& line : failed) lines.push(line);

    JsonNode body = JsonNode::object();
    body.set("ok", ok);
    body.set("failed", std::move(lines));
    return json(ok ? 200 : 422, body);
}

http::Response Api::command(const http::Request& request, const Match&)
{
    JsonNode body;
    try
    {
        body = utils::json::parse(request.body);
    }
    catch (const std::exception& e)
    {
        return jsonError(400, std::string("the body is not valid JSON: ") + e.what());
    }

    const JsonNode* field = body.isObject() ? body.find("command") : nullptr;
    if (!field || !field->isString()) return jsonError(400, "the body must be {\"command\": \"...\"}");

    const std::string line(field->asString());
    if (line.empty() || line.size() > MAX_LINE || !printable(line, true)) return jsonError(400, "invalid command line");

    const Outcome out = run(line, false);
    JsonNode reply = JsonNode::object();
    reply.set("ok", out.accepted);
    reply.set("output", out.output);
    return json(200, reply);
}
}
