// HttpServer.cpp

#include "http/HttpServer.h"

#include <exception>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "http/HttpWriter.h"
#include "tcp/rx/RxConsumer.h"

namespace http
{
namespace
{
using Clock = std::chrono::steady_clock;

// How long a connection we have already shut down may wait for the peer to finish.
constexpr std::chrono::seconds CLOSING_GRACE{5};
}

Server::Server(transport::tcp::Tcp& stack, Handler onRequest, Config settings)
    : tcp(stack), handler(std::move(onRequest)), config(settings)
{
}

Server::~Server() = default;

bool Server::listen(const transport::tcp::TcpEndpoint& local)
{
    transport::tcp::ListenOptions opts;
    opts.onAccept = &Server::onAccept;
    opts.onAcceptUser = this;
    opts.acceptConnCallback = &Server::onEvent;
    opts.acceptedConnUser = this;
    opts.recvCallback = &Server::onReceive;
    opts.recvUser = this;

    // The stack throws when it cannot bind, for one, when the port is taken.
    try
    {
        listener = tcp.listen(local, opts);
    }
    catch (const std::exception&)
    {
        return false;
    }
    return listener.ok();
}

void Server::sweep()
{
    const Clock::time_point now = Clock::now();
    for (auto it = peers.begin(); it != peers.end();)
    {
        const Peer& peer = it->second;
        const bool gone = peer.dead || (peer.closing && peer.conn.state() == transport::tcp::TcpState::CLOSED);
        const bool idle = now - peer.lastActive > (peer.closing ? CLOSING_GRACE : config.idleTimeout);
        if (gone || idle) it = peers.erase(it);
        else ++it;
    }
}

void Server::onAccept(transport::tcp::AcceptCallbackCtx& ctx) noexcept
{
    static_cast<Server*>(ctx.user)->accepted(ctx);
}

void Server::onReceive(transport::tcp::RecvCallbackCtx& ctx) noexcept
{
    static_cast<Server*>(ctx.user)->received(ctx);
}

void Server::onEvent(transport::tcp::ConnCallbackCtx& ctx) noexcept
{
    auto* self = static_cast<Server*>(ctx.user);
    if (ctx.ev.type != transport::tcp::TcpEventType::PEER_CLOSED && ctx.ev.type != transport::tcp::TcpEventType::ERROR) return;

    const auto it = self->peers.find(ctx.id);
    if (it != self->peers.end()) it->second.dead = true;
}

void Server::accepted(transport::tcp::AcceptCallbackCtx& ctx)
{
    if (peers.size() >= config.maxConnections)
    {
        ctx.newConn.disconnect();
        return;
    }

    const transport::tcp::ConnId id = ctx.newConn.getId();
    peers.emplace(id, Peer{std::move(ctx.newConn), Parser(config.limits), Clock::now()});
}

void Server::received(transport::tcp::RecvCallbackCtx& ctx)
{
    const std::span<uint8_t>& bytes = ctx.consumer.get();

    const auto it = peers.find(ctx.id);
    if (it == peers.end() || it->second.closing || it->second.dead)
    {
        ctx.consumer.commit(bytes.size());
        return;
    }

    Peer& peer = it->second;
    peer.lastActive = Clock::now();
    peer.parser.feed(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    ctx.consumer.commit(bytes.size());

    while (!peer.closing && peer.parser.state() == Parser::State::COMPLETE)
        answer(peer, peer.parser.take());

    if (!peer.closing && peer.parser.state() == Parser::State::ERROR)
    {
        const uint16_t status = peer.parser.errorStatus();
        const Response response = Response::of(status, "text/plain", std::string(reasonPhrase(status)) + "\n");
        if (send(peer, serialize(response, false))) finish(peer);
    }
}

void Server::answer(Peer& peer, const Request& request)
{
    const Response response = handle(request);
    if (!send(peer, serialize(response, request.keepAlive, request.method == Method::HEAD))) return;
    if (!request.keepAlive) finish(peer);
}

Response Server::handle(const Request& request) noexcept
{
    try
    {
        return handler(request);
    }
    catch (...)
    {
        return Response::of(500, "text/plain", "Internal Server Error\n");
    }
}

bool Server::send(Peer& peer, const std::string& bytes)
{
    const auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
    size_t sent = 0;
    while (sent < bytes.size())
    {
        const size_t n = peer.conn.write(std::span<const uint8_t>(data + sent, bytes.size() - sent));
        if (n == 0)
        {
            // The TX pool is dry: the reply cannot be queued, so the connection cannot be answered.
            peer.dead = true;
            peer.closing = true;
            peer.conn.disconnect();
            return false;
        }
        sent += n;
    }
    peer.conn.flush();
    return true;
}

void Server::finish(Peer& peer)
{
    peer.closing = true;
    peer.conn.shutdown(transport::tcp::TcpShutdown::WRITE);
}
}
