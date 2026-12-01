// HttpTest.cpp

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include <Global.h>
#include <IPAddress.h>
#include <RCU.hpp>
#include <VirtualRouter.h>
#include <http/HttpMessage.h>
#include <http/HttpParser.h>
#include <http/HttpServer.h>
#include <http/HttpWriter.h>

#include "mocks/MockFileSystem.hpp"

using http::Parser;

namespace
{
constexpr const char* GET_ROOT = "GET / HTTP/1.1\r\nHost: r\r\n\r\n";

Parser::State feedAll(Parser& p, std::string_view text)
{
    return p.feed(text);
}
}

class Internal_HttpParserTest : public ::testing::Test {};

// REQUEST LINE AND HEADERS

TEST_F(Internal_HttpParserTest, ParsesARequestLineAndHeaders)
{
    Parser p;
    ASSERT_EQ(feedAll(p, "GET /v1/show/ip/route?vrf=a%20b HTTP/1.1\r\nHost: r\r\nAccept:  text/plain \r\n\r\n"), Parser::State::COMPLETE);

    const http::Request r = p.take();
    EXPECT_EQ(r.method, http::Method::GET);
    EXPECT_EQ(r.target, "/v1/show/ip/route?vrf=a%20b");
    EXPECT_EQ(r.path, "/v1/show/ip/route");
    EXPECT_EQ(r.query, "vrf=a%20b");
    EXPECT_EQ(r.header("accept"), "text/plain");
    EXPECT_EQ(r.header("HOST"), "r");
    EXPECT_TRUE(r.keepAlive);
    EXPECT_TRUE(r.body.empty());
}

TEST_F(Internal_HttpParserTest, WaitsForTheRestOfAHead)
{
    Parser p;
    EXPECT_EQ(feedAll(p, "GET / HTTP/1.1\r\nHo"), Parser::State::NEED_MORE);
    EXPECT_EQ(feedAll(p, "st: r\r\n"), Parser::State::NEED_MORE);
    EXPECT_EQ(feedAll(p, "\r\n"), Parser::State::COMPLETE);
}

TEST_F(Internal_HttpParserTest, ReadsABodyThatArrivesInPieces)
{
    Parser p;
    EXPECT_EQ(feedAll(p, "POST /x HTTP/1.1\r\nHost: r\r\nContent-Length: 11\r\n\r\nhello"), Parser::State::NEED_MORE);
    EXPECT_EQ(feedAll(p, " wor"), Parser::State::NEED_MORE);
    ASSERT_EQ(feedAll(p, "ld"), Parser::State::COMPLETE);
    EXPECT_EQ(p.take().body, "hello world");
}

TEST_F(Internal_HttpParserTest, HandsOutPipelinedRequestsInOrder)
{
    Parser p;
    ASSERT_EQ(feedAll(p, "GET /a HTTP/1.1\r\nHost: r\r\n\r\nPOST /b HTTP/1.1\r\nHost: r\r\nContent-Length: 2\r\n\r\nhiGET /c HTTP/1.1\r\nHost: r\r\n\r\n"),
              Parser::State::COMPLETE);

    EXPECT_EQ(p.take().path, "/a");
    ASSERT_EQ(p.state(), Parser::State::COMPLETE);
    const http::Request b = p.take();
    EXPECT_EQ(b.path, "/b");
    EXPECT_EQ(b.body, "hi");
    ASSERT_EQ(p.state(), Parser::State::COMPLETE);
    EXPECT_EQ(p.take().path, "/c");
    EXPECT_EQ(p.state(), Parser::State::NEED_MORE);
    EXPECT_EQ(p.buffered(), 0u);
}

TEST_F(Internal_HttpParserTest, IgnoresEmptyLinesBeforeTheRequestLine)
{
    Parser p;
    ASSERT_EQ(feedAll(p, "\r\n\r\nGET / HTTP/1.1\r\nHost: r\r\n\r\n"), Parser::State::COMPLETE);
    EXPECT_EQ(p.take().path, "/");
}

// KEEP-ALIVE

TEST_F(Internal_HttpParserTest, KeepAliveFollowsTheVersionAndTheConnectionHeader)
{
    {
        Parser p;
        ASSERT_EQ(feedAll(p, "GET / HTTP/1.0\r\n\r\n"), Parser::State::COMPLETE);
        EXPECT_FALSE(p.take().keepAlive);
    }
    {
        Parser p;
        ASSERT_EQ(feedAll(p, "GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n"), Parser::State::COMPLETE);
        EXPECT_TRUE(p.take().keepAlive);
    }
    {
        Parser p;
        ASSERT_EQ(feedAll(p, "GET / HTTP/1.1\r\nHost: r\r\nConnection: Upgrade, Close\r\n\r\n"), Parser::State::COMPLETE);
        EXPECT_FALSE(p.take().keepAlive);
    }
}

// REFUSALS

TEST_F(Internal_HttpParserTest, RefusesWhatIsNotValidHttp)
{
    const struct { const char* text; uint16_t status; } cases[] = {
        {"GET / HTTP/1.1\r\n\r\n", 400},                                            // 1.1 needs Host.
        {"GET / HTTP/2.0\r\nHost: r\r\n\r\n", 505},
        {"GET / SPDY/1\r\nHost: r\r\n\r\n", 400},
        {"BREW / HTTP/1.1\r\nHost: r\r\n\r\n", 501},
        {"GET /a b HTTP/1.1\r\nHost: r\r\n\r\n", 400},                              // Space in the target.
        {"GET a HTTP/1.1\r\nHost: r\r\n\r\n", 400},                                 // Not origin-form.
        {"GET / HTTP/1.1\r\nHost: r\r\n folded\r\n\r\n", 400},                      // Obsolete line folding.
        {"GET / HTTP/1.1\r\nHost : r\r\n\r\n", 400},                                // Space before the colon.
        {"GET / HTTP/1.1\r\nHost: r\r\nBad Name: x\r\n\r\n", 400},
        {"POST / HTTP/1.1\r\nHost: r\r\nTransfer-Encoding: chunked\r\n\r\n", 501},
        {"POST / HTTP/1.1\r\nHost: r\r\nContent-Length: abc\r\n\r\n", 400},
        {"POST / HTTP/1.1\r\nHost: r\r\nContent-Length: -1\r\n\r\n", 400},
        {"POST / HTTP/1.1\r\nHost: r\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\n", 400},
    };

    for (const auto& c : cases)
    {
        Parser p;
        EXPECT_EQ(feedAll(p, c.text), Parser::State::ERROR) << c.text;
        EXPECT_EQ(p.errorStatus(), c.status) << c.text;
    }
}

TEST_F(Internal_HttpParserTest, AcceptsRepeatedEqualContentLengths)
{
    Parser p;
    ASSERT_EQ(feedAll(p, "POST / HTTP/1.1\r\nHost: r\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nok"), Parser::State::COMPLETE);
    EXPECT_EQ(p.take().body, "ok");
}

TEST_F(Internal_HttpParserTest, EnforcesTheSizeLimits)
{
    {
        Parser::Limits limits;
        limits.maxHeadBytes = 64;
        Parser p(limits);
        EXPECT_EQ(feedAll(p, std::string("GET /") + std::string(100, 'a') + " HTTP/1.1\r\nHost: r\r\n\r\n"), Parser::State::ERROR);
        EXPECT_EQ(p.errorStatus(), 431);
    }
    {
        Parser::Limits limits;
        limits.maxHeadBytes = 64;
        Parser p(limits);
        EXPECT_EQ(feedAll(p, std::string("GET / HTTP/1.1\r\nX: ") + std::string(100, 'a')), Parser::State::ERROR); // No end in sight.
        EXPECT_EQ(p.errorStatus(), 431);
    }
    {
        Parser::Limits limits;
        limits.maxHeaders = 2;
        Parser p(limits);
        EXPECT_EQ(feedAll(p, "GET / HTTP/1.1\r\nHost: r\r\nA: 1\r\nB: 2\r\n\r\n"), Parser::State::ERROR);
        EXPECT_EQ(p.errorStatus(), 431);
    }
    {
        Parser::Limits limits;
        limits.maxBodyBytes = 4;
        Parser p(limits);
        EXPECT_EQ(feedAll(p, "POST / HTTP/1.1\r\nHost: r\r\nContent-Length: 5\r\n\r\n"), Parser::State::ERROR);
        EXPECT_EQ(p.errorStatus(), 413);
    }
}

TEST_F(Internal_HttpParserTest, AnErrorIsFinal)
{
    Parser p;
    ASSERT_EQ(feedAll(p, "BREW / HTTP/1.1\r\n\r\n"), Parser::State::ERROR);
    EXPECT_EQ(feedAll(p, GET_ROOT), Parser::State::ERROR);
}

// MESSAGE HELPERS

TEST(Internal_HttpMessageTest, PercentDecodingKeepsMalformedEscapes)
{
    EXPECT_EQ(http::percentDecode("a%20b"), "a b");
    EXPECT_EQ(http::percentDecode("%2Fx%2f"), "/x/");
    EXPECT_EQ(http::percentDecode("100%"), "100%");
    EXPECT_EQ(http::percentDecode("%zz"), "%zz");
    EXPECT_EQ(http::percentDecode("a+b"), "a+b");
}

TEST(Internal_HttpMessageTest, SetReplacesAHeaderOfTheSameNameIgnoringCase)
{
    http::Response r;
    r.set("Content-Type", "a");
    r.set("content-type", "b");
    ASSERT_EQ(r.headers.size(), 1u);
    EXPECT_EQ(r.header("CONTENT-TYPE"), "b");
}

// WRITER

TEST(Internal_HttpWriterTest, WritesTheStatusLineHeadersAndBody)
{
    http::Response r = http::Response::of(404, "text/plain", "gone");
    EXPECT_EQ(http::serialize(r, true),
              "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nContent-Length: 4\r\nConnection: keep-alive\r\n\r\ngone");
}

TEST(Internal_HttpWriterTest, ALengthTheHandlerSetIsReplacedByTheRealOne)
{
    http::Response r = http::Response::of(200, "text/plain", "abc");
    r.set("Content-Length", "999");
    r.set("Connection", "upgrade");
    const std::string wire = http::serialize(r, false);
    EXPECT_NE(wire.find("Content-Length: 3\r\n"), std::string::npos);
    EXPECT_EQ(wire.find("999"), std::string::npos);
    EXPECT_NE(wire.find("Connection: close\r\n"), std::string::npos);
    EXPECT_EQ(wire.find("upgrade"), std::string::npos);
}

TEST(Internal_HttpWriterTest, AHeadReplyKeepsTheLengthButNotTheBody)
{
    const std::string wire = http::serialize(http::Response::of(200, "text/plain", "abc"), true, true);
    EXPECT_NE(wire.find("Content-Length: 3\r\n"), std::string::npos);
    EXPECT_EQ(wire.substr(wire.size() - 4), "\r\n\r\n");
}

TEST(Internal_HttpWriterTest, LineBreaksInAHeaderValueCannotSplitTheResponse)
{
    http::Response r;
    r.set("X-Echo", "a\r\nSet-Cookie: x=1");
    const std::string wire = http::serialize(r, true);
    EXPECT_EQ(wire.find("\r\nSet-Cookie"), std::string::npos);
    EXPECT_NE(wire.find("X-Echo: a  Set-Cookie: x=1\r\n"), std::string::npos);
}

// SERVER OVER LOOPBACK

namespace
{
// Every test takes its own port so reruns and parallel suites never collide.
uint16_t nextPort()
{
    static uint16_t port = 21700;
    return port++;
}

int rawConnect(uint16_t port)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    sockaddr_in sin{};
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&sin), sizeof(sin)) != 0)
    {
        ::close(fd);
        return -1;
    }
    return fd;
}

transport::tcp::TcpEndpoint loopbackEndpoint(uint16_t port)
{
    types::IPAddress address;
    address.setV4(0x7F000001);
    return transport::tcp::TcpEndpoint{address, port};
}
}

class Internal_HttpServerTest : public ::testing::Test
{
protected:
    cli::MockFileSystem fs;
    core::Global* global = nullptr;
    core::VirtualRouter* vrf = nullptr;

    void SetUp() override
    {
        utils::RCU::registerThread();
        core::GlobalProperties props(fs);
        props.enableDummies = true;
        props.enableRouting = false;
        props.threadPoolCapacity = (1 << 8);
        global = new core::Global(props);
        vrf = global->getRoutingInstance(DEFAULT_VRF, types::AddressFamily::IPv4);
    }

    void TearDown() override
    {
        delete global;
        utils::RCU::unregisterThread();
    }

    transport::tcp::Tcp& tcp() { return vrf->getTcp(); }

    static void send(int fd, std::string_view text)
    {
        ASSERT_EQ(::send(fd, text.data(), text.size(), MSG_NOSIGNAL), static_cast<ssize_t>(text.size()));
    }

    // Pumps the stack and reads from fd until done(received) holds, the peer closes, or the budget runs out.
    template <typename Done>
    std::string exchange(http::Server& server, int fd, Done done, int rounds = 400)
    {
        std::string received;
        for (int i = 0; i < rounds; ++i)
        {
            tcp().pump(1);
            server.sweep();

            pollfd pfd{fd, POLLIN, 0};
            if (::poll(&pfd, 1, 0) > 0)
            {
                char buf[4096];
                const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                if (n <= 0) break; // Closed.
                received.append(buf, static_cast<size_t>(n));
            }
            if (done(received)) break;
        }
        return received;
    }

    // True once a reply with a Content-Length has all of its body.
    static bool whole(const std::string& wire)
    {
        const size_t end = wire.find("\r\n\r\n");
        if (end == std::string::npos) return false;
        const size_t at = wire.find("Content-Length: ");
        if (at == std::string::npos) return true;
        return wire.size() >= end + 4 + std::stoul(wire.substr(at + 16));
    }
};

TEST_F(Internal_HttpServerTest, AnswersAGetThroughTheTcpStack)
{
    http::Server server(tcp(), {[](void*, const http::Request& r) {
        return http::Response::of(200, "text/plain", "you asked for " + r.path);
    }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, "GET /hello HTTP/1.1\r\nHost: r\r\n\r\n");

    const std::string wire = exchange(server, fd, whole);
    EXPECT_EQ(wire.rfind("HTTP/1.1 200 OK\r\n", 0), 0u) << wire;
    EXPECT_NE(wire.find("\r\n\r\nyou asked for /hello"), std::string::npos) << wire;
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, KeepsAConnectionOpenForTheNextRequest)
{
    int served = 0;
    http::Server server(tcp(), {[](void* count, const http::Request&) {
        return http::Response::of(200, "text/plain", "n=" + std::to_string(++*static_cast<decltype(served)*>(count)));
    }, &served});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);

    send(fd, GET_ROOT);
    EXPECT_NE(exchange(server, fd, whole).find("n=1"), std::string::npos);

    send(fd, GET_ROOT);
    const std::string second = exchange(server, fd, whole);
    EXPECT_NE(second.find("n=2"), std::string::npos) << second;
    EXPECT_NE(second.find("Connection: keep-alive"), std::string::npos);
    EXPECT_EQ(server.connections(), 1u);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, AnswersPipelinedRequestsInOrder)
{
    http::Server server(tcp(), {[](void*, const http::Request& r) { return http::Response::of(200, "text/plain", r.path); }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, "GET /one HTTP/1.1\r\nHost: r\r\n\r\nGET /two HTTP/1.1\r\nHost: r\r\n\r\n");

    const std::string wire = exchange(server, fd, [](const std::string& w) { return w.find("/two") != std::string::npos; });
    const size_t one = wire.find("\r\n\r\n/one");
    const size_t two = wire.find("\r\n\r\n/two");
    ASSERT_NE(one, std::string::npos) << wire;
    ASSERT_NE(two, std::string::npos) << wire;
    EXPECT_LT(one, two);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, ReadsABodyAndPassesItToTheHandler)
{
    http::Server server(tcp(), {[](void*, const http::Request& r) {
        return http::Response::of(200, "text/plain", std::string(http::methodName(r.method)) + ":" + r.body);
    }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, "POST /x HTTP/1.1\r\nHost: r\r\nContent-Length: 5\r\n\r\nhel");
    for (int i = 0; i < 20; ++i) tcp().pump(1);
    send(fd, "lo");

    EXPECT_NE(exchange(server, fd, whole).find("\r\n\r\nPOST:hello"), std::string::npos);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, AHeadReplyHasNoBody)
{
    http::Server server(tcp(), {[](void*, const http::Request&) { return http::Response::of(200, "text/plain", "body"); }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, "HEAD / HTTP/1.1\r\nHost: r\r\n\r\n");

    const std::string wire = exchange(server, fd, [](const std::string& w) { return w.find("\r\n\r\n") != std::string::npos; });
    EXPECT_NE(wire.find("Content-Length: 4"), std::string::npos) << wire;
    for (int i = 0; i < 20; ++i) tcp().pump(1);
    EXPECT_EQ(wire.find("body"), std::string::npos);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, AnswersAMalformedRequestAndClosesTheConnection)
{
    http::Server server(tcp(), {[](void*, const http::Request&) { return http::Response::of(200, "text/plain", "never"); }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, "BREW / HTTP/1.1\r\nHost: r\r\n\r\n");

    // Read until the peer closes, so the whole reply is in hand.
    const std::string wire = exchange(server, fd, [](const std::string&) { return false; });
    EXPECT_EQ(wire.rfind("HTTP/1.1 501 Not Implemented\r\n", 0), 0u) << wire;
    EXPECT_NE(wire.find("Connection: close"), std::string::npos);
    EXPECT_EQ(wire.find("never"), std::string::npos);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, AHandlerThatThrowsGetsA500AndTheServerLivesOn)
{
    int calls = 0;
    http::Server server(tcp(), {[](void* count, const http::Request&) -> http::Response {
        if (++*static_cast<decltype(calls)*>(count) == 1) throw std::runtime_error("boom");
        return http::Response::of(200, "text/plain", "fine");
    }, &calls});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, GET_ROOT);
    EXPECT_EQ(exchange(server, fd, whole).rfind("HTTP/1.1 500 ", 0), 0u);

    send(fd, GET_ROOT);
    EXPECT_NE(exchange(server, fd, whole).find("fine"), std::string::npos);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, SweepDropsAConnectionThePeerClosed)
{
    http::Server server(tcp(), {[](void*, const http::Request&) { return http::Response::of(200, "text/plain", "x"); }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    send(fd, GET_ROOT);
    exchange(server, fd, whole);
    ASSERT_EQ(server.connections(), 1u);

    ::close(fd);
    for (int i = 0; i < 200 && server.connections() != 0; ++i)
    {
        tcp().pump(1);
        server.sweep();
    }
    EXPECT_EQ(server.connections(), 0u);
}

TEST_F(Internal_HttpServerTest, SweepDropsAnIdleConnection)
{
    http::Server::Config config;
    config.idleTimeout = std::chrono::seconds(0);
    http::Server server(tcp(), {[](void*, const http::Request&) { return http::Response{}; }, nullptr}, config);
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int fd = rawConnect(port);
    ASSERT_GE(fd, 0);
    for (int i = 0; i < 50 && server.connections() == 0; ++i) tcp().pump(1);
    ASSERT_EQ(server.connections(), 1u);

    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    server.sweep();
    EXPECT_EQ(server.connections(), 0u);
    ::close(fd);
}

TEST_F(Internal_HttpServerTest, RefusesConnectionsPastTheLimit)
{
    http::Server::Config config;
    config.maxConnections = 1;
    http::Server server(tcp(), {[](void*, const http::Request&) { return http::Response::of(200, "text/plain", "x"); }, nullptr}, config);
    const uint16_t port = nextPort();
    ASSERT_TRUE(server.listen(loopbackEndpoint(port)));

    const int first = rawConnect(port);
    ASSERT_GE(first, 0);
    for (int i = 0; i < 50 && server.connections() == 0; ++i) tcp().pump(1);
    ASSERT_EQ(server.connections(), 1u);

    const int second = rawConnect(port);
    ASSERT_GE(second, 0);
    send(second, GET_ROOT);

    // The second connection is accepted and closed at once, so it never gets a reply.
    EXPECT_TRUE(exchange(server, second, [](const std::string&) { return false; }, 100).empty());
    EXPECT_EQ(server.connections(), 1u);
    ::close(second);
    ::close(first);
}

TEST_F(Internal_HttpServerTest, ListenFailsOnAPortAlreadyInUse)
{
    http::Server one(tcp(), {[](void*, const http::Request&) { return http::Response{}; }, nullptr});
    http::Server two(tcp(), {[](void*, const http::Request&) { return http::Response{}; }, nullptr});
    const uint16_t port = nextPort();
    ASSERT_TRUE(one.listen(loopbackEndpoint(port)));
    EXPECT_FALSE(two.listen(loopbackEndpoint(port)));
}
