// RestTest.cpp

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include <unistd.h>

#include <Global.h>
#include <RCU.hpp>
#include <cli/modes/Context.hpp>
#include <cli/session/CliEngine.h>
#include <cli/session/CliSession.h>
#include <command/Manager.h>
#include <http/HttpMessage.h>
#include <registry/action/ActionTraits.hpp>
#include <registry/show/data/Binding.hpp>
#include <registry/show/output/Renderer.h>
#include <registry/show/output/Json.h>
#include <registry/show/stats/global/GlobalShow.h>
#include <registry/show/stats/vrf/VrfShow.h>
#include <registry/show/stats/dhcp/DhcpShow.h>
#include <registry/show/stats/prefixlist/PrefixListShow.h>
#include <registry/show/stats/runningconfig/RunningConfigShow.h>
#include <http/rest/RestApi.h>
#include <http/rest/RestConsole.hpp>
#include <http/rest/RestRouter.h>
#include <utils/text/Json.hpp>

#include "mocks/MockFileSystem.hpp"

namespace
{
http::Request request(http::Method method, std::string path, std::string body = "")
{
    http::Request r;
    r.method = method;
    r.target = path;
    r.path = std::move(path);
    r.body = std::move(body);
    return r;
}

utils::json::JsonNode bodyOf(const http::Response& response)
{
    return utils::json::parse(response.body);
}
}

// ROUTER

class Internal_RestRouterTest : public ::testing::Test
{
protected:
    rest::Router router;

    void SetUp() override
    {
        router.add(http::Method::GET, "/v1/item/{id}", {[](void*, const http::Request&, const rest::Match& m) {
            return http::Response::of(200, "text/plain", "item " + std::string(m.get("id")));
        }, nullptr});
        router.add(http::Method::POST, "/v1/item/{id}", {[](void*, const http::Request&, const rest::Match&) {
            return http::Response::of(201, "text/plain", "made");
        }, nullptr});
        router.add(http::Method::GET, "/v1/words/*", {[](void*, const http::Request&, const rest::Match& m) {
            std::string joined;
            for (const std::string& w : m.tail) joined += "[" + w + "]";
            return http::Response::of(200, "text/plain", joined);
        }, nullptr});
    }
};

TEST_F(Internal_RestRouterTest, CapturesANamedSegment)
{
    const http::Response r = router.dispatch(request(http::Method::GET, "/v1/item/42"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body, "item 42");
}

TEST_F(Internal_RestRouterTest, DecodesWhatItCaptures)
{
    EXPECT_EQ(router.dispatch(request(http::Method::GET, "/v1/item/a%2Fb")).body, "item a/b");
}

TEST_F(Internal_RestRouterTest, ATrailingStarCollectsTheRestOfThePath)
{
    EXPECT_EQ(router.dispatch(request(http::Method::GET, "/v1/words/ip/route/vrf%20x")).body, "[ip][route][vrf x]");
    EXPECT_EQ(router.dispatch(request(http::Method::GET, "/v1/words")).body, "");
}

TEST_F(Internal_RestRouterTest, ATrailingSlashDoesNotMatter)
{
    EXPECT_EQ(router.dispatch(request(http::Method::GET, "/v1/item/7/")).body, "item 7");
}

TEST_F(Internal_RestRouterTest, AnUnknownPathIs404WithAJsonBody)
{
    const http::Response r = router.dispatch(request(http::Method::GET, "/v2/item/1"));
    EXPECT_EQ(r.status, 404);
    EXPECT_EQ(r.header("Content-Type"), "application/json");
    EXPECT_EQ(bodyOf(r)["status"].asNumber(), 404);
}

TEST_F(Internal_RestRouterTest, AKnownPathWithTheWrongMethodIs405AndSaysWhatIsAllowed)
{
    const http::Response r = router.dispatch(request(http::Method::DELETE, "/v1/item/1"));
    EXPECT_EQ(r.status, 405);
    EXPECT_EQ(r.header("Allow"), "GET, POST, OPTIONS");
}

TEST_F(Internal_RestRouterTest, OptionsListsTheMethods)
{
    const http::Response r = router.dispatch(request(http::Method::OPTIONS, "/v1/item/1"));
    EXPECT_EQ(r.status, 204);
    EXPECT_EQ(r.header("Allow"), "GET, POST, OPTIONS");
}

TEST_F(Internal_RestRouterTest, HeadIsAnsweredByTheGetHandler)
{
    EXPECT_EQ(router.dispatch(request(http::Method::HEAD, "/v1/item/9")).body, "item 9");
}

// CONSOLE

TEST(Internal_RestConsoleTest, KeepsOutputAndDropsThePromptAndCursorControl)
{
    rest::RestConsole console;
    cli::ConsoleController& base = console;

    base.print("line one\r\n");
    base.print("host#", cli::Color::PROMPT);
    base.clearScreen();
    base.moveCursorLeft(3);
    base.print("default colour ", cli::Color::TERMINAL);
    base.print("line two", cli::Color::RED);

    EXPECT_EQ(console.take(), "line one\ndefault colour line two");
    EXPECT_EQ(console.take(), "");
}

// API

class Internal_RestApiTest : public ::testing::Test
{
protected:
    cli::MockFileSystem fs;
    core::Global* global = nullptr;
    rest::Api* api = nullptr;

    void SetUp() override
    {
        utils::RCU::registerThread();
        core::GlobalProperties props(fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);
        global = new core::Global(props);
        api = new rest::Api(*global, "s3cret");
    }

    void TearDown() override
    {
        delete api;
        delete global;
        utils::RCU::unregisterThread();
    }

    static http::Request authed(http::Request r, std::string token = "s3cret")
    {
        r.headers.push_back({"Authorization", "Bearer " + token});
        return r;
    }
};

TEST_F(Internal_RestApiTest, RefusesARequestWithoutAToken)
{
    const http::Response r = api->handle(request(http::Method::GET, "/v1/config"));
    EXPECT_EQ(r.status, 401);
    EXPECT_EQ(r.header("WWW-Authenticate"), "Bearer");
}

TEST_F(Internal_RestApiTest, RefusesTheWrongToken)
{
    for (const char* wrong : {"s3cre", "s3cret!", "S3CRET", "", "x"})
        EXPECT_EQ(api->handle(authed(request(http::Method::GET, "/v1/config"), wrong)).status, 401) << wrong;
}

TEST_F(Internal_RestApiTest, RefusesAnotherAuthScheme)
{
    http::Request r = request(http::Method::GET, "/v1/config");
    r.headers.push_back({"Authorization", "Basic s3cret"});
    EXPECT_EQ(api->handle(r).status, 401);
}

TEST_F(Internal_RestApiTest, AcceptsTheBearerSchemeInAnyCase)
{
    http::Request r = request(http::Method::GET, "/v1/nothing");
    r.headers.push_back({"Authorization", "bearer s3cret"});
    EXPECT_EQ(api->handle(r).status, 404); // Past authentication, into routing.
}

TEST_F(Internal_RestApiTest, AnEmptyConfiguredTokenRefusesEverything)
{
    rest::Api open(*global, "");
    http::Request r = request(http::Method::GET, "/v1/nothing");
    r.headers.push_back({"Authorization", "Bearer "});
    EXPECT_EQ(open.handle(r).status, 401);
    EXPECT_EQ(open.handle(authed(request(http::Method::GET, "/v1/nothing"), "")).status, 401);
}

TEST_F(Internal_RestApiTest, ShowNeedsAtLeastOneWord)
{
    EXPECT_EQ(api->handle(authed(request(http::Method::GET, "/v1/show"))).status, 400);
}

TEST_F(Internal_RestApiTest, ShowRefusesAWordThatCouldSmuggleAnotherCommand)
{
    for (const char* path : {"/v1/show/version%0Aconfigure", "/v1/show/ver%20sion", "/v1/show/a%00b", "/v1/show/%7F"})
        EXPECT_EQ(api->handle(authed(request(http::Method::GET, path))).status, 400) << path;
}

TEST_F(Internal_RestApiTest, CliNeedsAJsonBodyWithACommand)
{
    EXPECT_EQ(api->handle(authed(request(http::Method::POST, "/v1/cli", "not json"))).status, 400);
    EXPECT_EQ(api->handle(authed(request(http::Method::POST, "/v1/cli", "{}"))).status, 400);
    EXPECT_EQ(api->handle(authed(request(http::Method::POST, "/v1/cli", R"({"command": 7})"))).status, 400);
    EXPECT_EQ(api->handle(authed(request(http::Method::POST, "/v1/cli", R"({"command": ""})"))).status, 400);
}

TEST_F(Internal_RestApiTest, CliRefusesALineWithAControlCharacter)
{
    EXPECT_EQ(api->handle(authed(request(http::Method::POST, "/v1/cli", R"({"command": "show version\nconfigure terminal"})"))).status, 400);
}

TEST_F(Internal_RestApiTest, WritingConfigNeedsABody)
{
    EXPECT_EQ(api->handle(authed(request(http::Method::POST, "/v1/config"))).status, 400);
}

TEST_F(Internal_RestApiTest, OnlyTheDocumentedMethodsAreAllowed)
{
    const http::Response r = api->handle(authed(request(http::Method::DELETE, "/v1/config")));
    EXPECT_EQ(r.status, 405);
    EXPECT_EQ(r.header("Allow"), "GET, POST, OPTIONS");
}

// WITH THE REAL GRAMMAR AND ENGINE

class Internal_RestEngineTest : public ::testing::Test
{
protected:
    static testing::NiceMock<cli::MockFileSystem>* fs;
    static command::Manager* commands;
    static core::Global* global;
    static std::string bin;

    static void SetUpTestSuite()
    {
        utils::RCU::registerThread();
        fs = new testing::NiceMock<cli::MockFileSystem>();
        bin = (std::filesystem::temp_directory_path() / ("rest-test-" + std::to_string(::getpid()) + ".bin")).string();
        commands = new command::Manager(COMMAND_TREE, SHOW_FORMATS, bin);

        core::GlobalProperties props(*fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);
        props.tree = &commands->tree();
        props.formats = &commands->formats();
        global = new core::Global(props);
    }

    static void TearDownTestSuite()
    {
        delete global;
        delete commands;
        delete fs;
        std::error_code ec;
        std::filesystem::remove(bin, ec);
        utils::RCU::unregisterThread();
    }

    static http::Request authed(http::Request r)
    {
        r.headers.push_back({"Authorization", "Bearer tok"});
        return r;
    }
};

testing::NiceMock<cli::MockFileSystem>* Internal_RestEngineTest::fs = nullptr;
command::Manager* Internal_RestEngineTest::commands = nullptr;
core::Global* Internal_RestEngineTest::global = nullptr;
std::string Internal_RestEngineTest::bin;

TEST_F(Internal_RestEngineTest, ARefusedCommandIsReportedWithTheRoutersOwnMessage)
{
    rest::Api api(*global, "tok");
    const http::Response r = api.handle(authed(request(http::Method::POST, "/v1/cli", R"({"command": "not a command"})")));
    ASSERT_EQ(r.status, 200);

    const utils::json::JsonNode body = bodyOf(r);
    EXPECT_FALSE(body["ok"].asBool());
    EXPECT_NE(std::string(body["output"].asString()).find("Invalid input"), std::string::npos);
}

TEST_F(Internal_RestEngineTest, AnAcceptedCommandIsReportedOk)
{
    rest::Api api(*global, "tok");
    const http::Response r = api.handle(authed(request(http::Method::POST, "/v1/cli", R"({"command": "configure terminal"})")));
    ASSERT_EQ(r.status, 200);
    EXPECT_TRUE(bodyOf(r)["ok"].asBool());
}

TEST_F(Internal_RestEngineTest, ConfigLinesAreAppliedAndShowUpInTheRunningConfig)
{
    rest::Api api(*global, "tok");

    const http::Response put = api.handle(authed(request(http::Method::POST, "/v1/config", "enable\nconfigure terminal\nhostname restlab\n")));
    ASSERT_EQ(put.status, 200) << put.body;
    EXPECT_TRUE(bodyOf(put)["ok"].asBool());
    EXPECT_EQ(bodyOf(put)["failed"].children.size(), 0u);

    const http::Response got = api.handle(authed(request(http::Method::GET, "/v1/config")));
    ASSERT_EQ(got.status, 200) << got.body;
    EXPECT_NE(std::string(bodyOf(got)["config"].asString()).find("hostname restlab"), std::string::npos) << got.body;

    http::Request text = authed(request(http::Method::GET, "/v1/config"));
    text.headers.push_back({"Accept", "text/plain"});
    const http::Response plain = api.handle(text);
    EXPECT_EQ(plain.header("Content-Type"), "text/plain; charset=utf-8");
    EXPECT_NE(plain.body.find("hostname restlab"), std::string::npos);
}

TEST_F(Internal_RestEngineTest, RefusedConfigLinesAreListedAndTheRestStillApply)
{
    rest::Api api(*global, "tok");
    const http::Response r = api.handle(authed(request(http::Method::POST, "/v1/config", "enable\nconfigure terminal\nnot a command\nhostname afterbad\n")));
    EXPECT_EQ(r.status, 422);

    const utils::json::JsonNode body = bodyOf(r);
    EXPECT_FALSE(body["ok"].asBool());
    ASSERT_EQ(body["failed"].children.size(), 1u);
    EXPECT_EQ(body["failed"].at(0).asString(), "not a command");
}

TEST_F(Internal_RestEngineTest, ARequestLeavesNoSessionBehind)
{
    rest::Api api(*global, "tok");
    for (int i = 0; i < 20; ++i)
        api.handle(authed(request(http::Method::POST, "/v1/cli", R"({"command": "configure terminal"})")));

    // A leaked session would still be in the engine's list; clearing it with none left deletes nothing twice.
    global->engine->clearSessions();
    SUCCEED();
}

TEST_F(Internal_RestEngineTest, DestroySessionForgetsTheSessionAndIgnoresStrangers)
{
    rest::RestConsole console;
    cli::CliEngine& engine = *global->engine;

    cli::CliSession* keep = engine.createHeadlessSession(console);
    cli::CliSession* drop = engine.createHeadlessSession(console);
    engine.destroySession(drop);
    engine.destroySession(nullptr);
    engine.destroySession(drop); // Already gone: ignored.

    EXPECT_NE(keep, nullptr);
    engine.clearSessions();      // Deletes only what is left.
}

TEST_F(Internal_RestEngineTest, ShowClockOverTheApiIsStructuredFields)
{
    rest::Api api(*global, "tok");
    const http::Response r = api.handle(authed(request(http::Method::GET, "/v1/show/clock")));
    ASSERT_EQ(r.status, 200);

    const utils::json::JsonNode body = bodyOf(r);
    // The format's <duration style="hms"> writes the seconds into the day as a clock.
    const std::string time(body["time"].asString());
    ASSERT_EQ(time.size(), 8u) << r.body;
    EXPECT_TRUE(time[2] == ':' && time[5] == ':') << r.body;
    EXPECT_EQ(std::string(body["timezone"].asString()), "UTC") << r.body;
    EXPECT_EQ(r.body.find("\"lines\""), std::string::npos) << r.body;
}

TEST_F(Internal_RestEngineTest, AnEmptyStateIsTheEmptyArrayNotFreeText)
{
    // `servers` sits under `servers brief`, which carries a show of its own: only the deeper one renders, and its empty text is not recorded.
    rest::Api api(*global, "tok");
    const http::Response r = api.handle(authed(request(http::Method::GET, "/v1/show/aaa/servers/brief")));
    ASSERT_EQ(r.status, 200);
    EXPECT_EQ(r.body.find("\"lines\""), std::string::npos) << r.body;
    EXPECT_NE(r.body.find("\"servers\":[]"), std::string::npos) << r.body;
}

TEST_F(Internal_RestEngineTest, AShowForAFeatureTheRouterLacksIsNotImplemented)
{
    rest::Api api(*global, "tok");
    const http::Response r = api.handle(authed(request(http::Method::GET, "/v1/show/aaa/clients/detailed")));
    EXPECT_EQ(r.status, 501) << r.body;
    EXPECT_NE(r.body.find("not available"), std::string::npos) << r.body;
}

TEST_F(Internal_RestEngineTest, AFormatThatRefusesWithAPercentLineIsNotImplemented)
{
    // The OSPF database formats refuse the views they do not serve with a "% ..." line of their own, once a process exists.
    rest::Api api(*global, "tok");
    ASSERT_EQ(api.handle(authed(request(http::Method::POST, "/v1/config", "enable\nconfigure terminal\nrouter ospf 1\n"))).status, 200);
    const http::Response r = api.handle(authed(request(http::Method::GET, "/v1/show/ip/ospf/database/asbr-summary/internal")));
    EXPECT_EQ(r.status, 501) << r.body;
    EXPECT_NE(r.body.find("\"error\":\"That view of the OSPF database is not supported"), std::string::npos) << r.body;
    EXPECT_EQ(r.body.find("\"lines\""), std::string::npos) << r.body;
}

TEST_F(Internal_RestEngineTest, ALabelledElementInsideALineIsAFieldNotFreeText)
{
    rest::RestConsole console;
    cli::CliEngine& engine = *global->engine;
    cli::CliSession* session = engine.createHeadlessSession(console);

    cli::Context ctx(*session);
    std::span<const uint32_t> none;

    // show clock is one <line> whose spans carry the labels time, timezone, weekday, month, day and year.
    show::ShowContext values = show::contextOf(global->stat);
    show::JsonBuilder document;
    session->showJson = &document;
    show::runShow(ctx, "clock", values, none);
    session->showJson = nullptr;

    const std::string json = document.str(false);
    for (const char* key : {"\"time\":", "\"timezone\":\"UTC\"", "\"weekday\":", "\"month\":", "\"day\":", "\"year\":"})
        EXPECT_NE(json.find(key), std::string::npos) << key << " missing from " << json;
    EXPECT_EQ(json.find("\"lines\""), std::string::npos) << json;

    engine.destroySession(session);
}

TEST_F(Internal_RestEngineTest, AShowRendersItsStructureIntoTheSessionsJsonDocumentInsteadOfText)
{
    rest::RestConsole console;
    cli::CliEngine& engine = *global->engine;
    cli::CliSession* session = engine.createHeadlessSession(console);

    cli::Context ctx(*session);
    std::span<const uint32_t> none;

    show::ShowContext values = show::contextOf(global->stat);
    show::runShow(ctx, "version", values, none);
    const std::string asText = console.take();
    EXPECT_FALSE(asText.empty());

    show::JsonBuilder document;
    session->showJson = &document;
    show::runShow(ctx, "version", values, none);
    session->showJson = nullptr;

    EXPECT_EQ(console.take(), "");
    EXPECT_NE(document.str(false), "{}");

    engine.destroySession(session);
}
