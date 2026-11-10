/**
 * @file HttpServer.h
 * @brief Serves HTTP/1.1 on one VRF's TCP stack; every request goes to a single handler.
 * @ingroup HTTP
 */

/**
 * @defgroup HTTP HTTP
 * @brief HTTP/1.1 parsing, writing and serving over the router's TCP stack.
 */

#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <chrono>
#include <cstddef>
#include <functional>
#include <unordered_map>

#include "http/HttpMessage.h"
#include "http/HttpParser.h"
#include "tcp/Tcp.h"

/**
 * @namespace http
 * @brief HTTP/1.1 message types, an incremental request parser, a response writer and a server over the TCP stack.
 *
 * The parser and writer know nothing of sockets; only Server touches transport::tcp.
 */
namespace http
{
/**
 * @brief Limits that keep a slow or hostile client from holding the server's resources.
 *
 * The defaults suit the management plane, where a handful of API clients is normal.
 */
struct ServerConfig
{
    ParserLimits limits;
    size_t maxConnections = 64;           ///< Connections past this are closed on accept.
    std::chrono::seconds idleTimeout{30}; ///< Idle time after which sweep() drops a connection.
};

/**
 * @brief Listens through a Tcp stack and answers each request with the handler's Response.
 * @ingroup HTTP
 *
 * Keeps connections alive and handles pipelined requests; a handler that throws is answered with 500.
 * Not thread-safe: the handler runs on whichever thread pumps the Tcp, and sweep() must be called from that thread.
 *
 * @warning The Tcp must outlive the Server.
 */
class Server
{
public:
    using Handler = std::function<Response(const Request&)>;

    using Config = ServerConfig;

    /**
     * @brief Creates a server that does not listen until listen() is called.
     *
     * @param stack     TCP stack of the VRF the server serves; it must outlive the Server.
     * @param onRequest Called for every complete request and must return the reply. An exception it throws is answered
     *                  with 500 instead of propagating into the TCP stack.
     * @param settings  Request size limits, connection cap and idle timeout.
     */
    Server(transport::tcp::Tcp& stack, Handler onRequest, Config settings = {});

    /**
     * @brief Closes the listening socket, then drops every connection.
     *
     * The listener is the last member, so it is destroyed first and no connection is accepted while the peers are torn down.
     */
    ~Server();

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    /**
     * @brief Starts accepting connections on @p local.
     *
     * The TCP stack throws when it cannot bind, for one when the port is already taken; that is reported as a
     * false return instead, so the caller can print a message and carry on.
     *
     * @param local Address and port to listen on.
     * @return True when the listener is up, false when the stack refused the endpoint.
     */
    bool listen(const transport::tcp::TcpEndpoint& local);

    /**
     * @brief Drops connections the peer has closed and those that have been idle too long.
     *
     * Connections are never reaped from inside a TCP callback, so the owner calls this between pumps of the stack.
     * A connection the server has already shut down gets a short fixed grace period for the peer to finish, then goes too.
     */
    void sweep();

    /// @brief Connections currently held, including ones sweep() has not yet reaped.
    size_t connections() const noexcept { return peers.size(); }

private:
    /// @brief One client connection together with the parser that holds its partly received request.
    struct Peer
    {
        transport::tcp::Connection conn;
        Parser parser;
        std::chrono::steady_clock::time_point lastActive;
        bool closing = false; ///< Our FIN is out; waiting for the peer to finish.
        bool dead = false;    ///< The peer closed or the socket errored.
    };

    // TCP CALLBACKS

    // The stack takes plain function pointers, so these recover the Server from the user pointer and forward to the members below.
    static void onAccept(transport::tcp::AcceptCallbackCtx& ctx) noexcept;
    static void onReceive(transport::tcp::RecvCallbackCtx& ctx) noexcept;
    static void onEvent(transport::tcp::ConnCallbackCtx& ctx) noexcept;

    /**
     * @brief Takes ownership of a new connection, or closes it when the connection cap is reached.
     * @param ctx The accepted connection, moved out on success.
     */
    void accepted(transport::tcp::AcceptCallbackCtx& ctx);

    /**
     * @brief Feeds received bytes to the connection's parser and answers every request that completes.
     *
     * Bytes are always committed to the stack. A parse error is answered once with the parser's status and the
     * connection is then shut down; bytes from a peer that is closing or dead are discarded.
     *
     * @param ctx The received bytes and the connection they came on.
     */
    void received(transport::tcp::RecvCallbackCtx& ctx);

    // REPLIES

    /**
     * @brief Runs the handler for @p request and writes its reply, closing the connection afterwards unless keep-alive.
     * @param peer    Connection the request arrived on.
     * @param request The complete request.
     */
    void answer(Peer& peer, const Request& request);

    /**
     * @brief Calls the handler, turning anything it throws into a 500.
     * @param request The request to answer.
     * @return The handler's reply, or a plain-text 500.
     */
    Response handle(const Request& request) noexcept;

    /**
     * @brief Queues @p bytes on the connection and flushes.
     *
     * @param peer  Connection to write to.
     * @param bytes Complete serialized reply.
     * @return True when all bytes were queued. False when the TX pool ran dry: the reply cannot be sent, so the
     *         connection is marked dead and disconnected.
     */
    bool send(Peer& peer, const std::string& bytes);

    /**
     * @brief Half-closes the connection after a reply: our FIN goes out, and the peer gets a grace period to finish.
     * @param peer Connection to shut down for writing.
     */
    void finish(Peer& peer);

    transport::tcp::Tcp& tcp;
    Handler handler;
    Config config;
    std::unordered_map<transport::tcp::ConnId, Peer> peers;
    transport::tcp::Listener listener; ///< Last, so it closes before the peers are torn down.
};
}

#endif // HTTP_SERVER_H
