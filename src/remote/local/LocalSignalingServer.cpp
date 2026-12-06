#include "LocalSignalingServer.hpp"

#include <rtc/rtc.hpp>

#include "../../log/Log.hpp"
#include "../signaling/SignalingMessages.hpp"

namespace mango::remote
{

LocalSignalingServer::LocalSignalingServer(SessionThread& thread, Callbacks callbacks)
    : m_thread(thread), m_callbacks(std::move(callbacks))
{
}

LocalSignalingServer::~LocalSignalingServer() { Stop(); }

bool LocalSignalingServer::Start(const std::string& bindAddress, std::uint16_t port)
{
    if (m_server)
    {
        return true;
    }

    if (port != 0 && !Listen(bindAddress, port))
    {
        Log::Info(LogCategory::Remote, "local signaling: port {} is taken; using another", port);
    }
    if (!m_server && !Listen(bindAddress, 0))
    {
        return false;
    }

    m_port = m_server->port();
    m_lifetime = std::make_shared<int>(0);
    m_server->onClient([this, alive = std::weak_ptr(m_lifetime)](std::shared_ptr<rtc::WebSocket> socket) {
        if (alive.expired())
        {
            return;
        }
        const auto id = m_nextId++;
        // Added before its first message can be posted.
        Post([this, id, socket] { OnClient(id, socket); });
        Watch(id, socket);
    });
    Log::Info(LogCategory::Remote, "local signaling: listening on {}:{}", bindAddress, m_port);
    return true;
}

bool LocalSignalingServer::Listen(const std::string& bindAddress, std::uint16_t port)
{
    rtc::WebSocketServer::Configuration configuration;
    configuration.port = port;
    configuration.bindAddress = bindAddress;
    configuration.maxMessageSize = kMaxMessageBytes;
    configuration.connectionTimeout = std::chrono::milliseconds(kFirstMessageTimeout);
    try
    {
        m_server = std::make_unique<rtc::WebSocketServer>(configuration);
        return true;
    }
    catch (const std::exception& error)
    {
        if (port == 0)
        {
            Log::Warning(LogCategory::Remote, "local signaling: can't listen on {}: {}", bindAddress, error.what());
        }
        return false;
    }
}

void LocalSignalingServer::Stop()
{
    m_lifetime.reset();
    auto connections = std::exchange(m_connections, {});
    for (auto& [id, connection] : connections)
    {
        m_thread.Cancel(connection.timer);
        connection.socket->resetCallbacks();
        connection.socket->close();
    }
    if (m_server)
    {
        m_server->stop();
        m_server.reset();
        Log::Info(LogCategory::Remote, "local signaling: stopped");
    }
    m_port = 0;
}

bool LocalSignalingServer::Send(ConnectionId connection, const std::string& text)
{
    const auto found = m_connections.find(connection);
    if (found == m_connections.end() || !found->second.socket->isOpen())
    {
        return false;
    }
    try
    {
        return found->second.socket->send(text);
    }
    catch (const std::exception&)
    {
        return false;
    }
}

bool LocalSignalingServer::IsKnownType(const std::string& type) { return type == "signal" || type == "lanPair"; }

void LocalSignalingServer::OnClient(ConnectionId id, std::shared_ptr<rtc::WebSocket> socket)
{
    if (m_connections.size() >= kMaxConnections)
    {
        Log::Warning(LogCategory::Remote, "local signaling: refused a connection, {} open", m_connections.size());
        socket->resetCallbacks();
        socket->close();
        return;
    }

    Connection connection{.socket = std::move(socket), .valid = false, .timer = 0};
    connection.timer = m_thread.PostAfter(kFirstMessageTimeout, [this, id, alive = std::weak_ptr(m_lifetime)] {
        if (alive.expired())
        {
            return;
        }
        const auto found = m_connections.find(id);
        if (found != m_connections.end() && !found->second.valid)
        {
            Log::Info(LogCategory::Remote, "local signaling: closed a connection that sent nothing valid");
            Close(id);
        }
    });
    m_connections.emplace(id, std::move(connection));
}

void LocalSignalingServer::Watch(ConnectionId id, const std::shared_ptr<rtc::WebSocket>& socket)
{
    const auto alive = std::weak_ptr(m_lifetime);
    socket->onMessage([this, id, alive](rtc::message_variant message) {
        if (auto* text = std::get_if<std::string>(&message); text && !alive.expired())
        {
            Post([this, id, text = std::move(*text)] { OnText(id, text); });
        }
    });
    socket->onClosed([this, id, alive] {
        if (!alive.expired())
        {
            Post([this, id] { OnClosed(id); });
        }
    });
}

void LocalSignalingServer::OnText(ConnectionId id, const std::string& text)
{
    auto found = m_connections.find(id);
    if (found == m_connections.end() || text.size() > kMaxMessageBytes)
    {
        return;
    }
    const auto envelope = signaling::Read<signaling::Envelope>(text);
    if (!envelope || !IsKnownType(envelope->type))
    {
        return;
    }
    const bool valid = m_callbacks.onMessage && m_callbacks.onMessage(id, envelope->type, text);

    // The callback may have closed it.
    found = m_connections.find(id);
    if (valid && found != m_connections.end() && !found->second.valid)
    {
        found->second.valid = true;
        m_thread.Cancel(std::exchange(found->second.timer, 0));
    }
}

void LocalSignalingServer::OnClosed(ConnectionId id)
{
    const auto found = m_connections.find(id);
    if (found == m_connections.end())
    {
        return;
    }
    m_thread.Cancel(found->second.timer);
    m_connections.erase(found);
    if (m_callbacks.onClosed)
    {
        m_callbacks.onClosed(id);
    }
}

void LocalSignalingServer::Close(ConnectionId id)
{
    const auto found = m_connections.find(id);
    if (found == m_connections.end())
    {
        return;
    }
    auto socket = found->second.socket;
    m_thread.Cancel(found->second.timer);
    m_connections.erase(found);
    socket->resetCallbacks();
    socket->close();
    if (m_callbacks.onClosed)
    {
        m_callbacks.onClosed(id);
    }
}

void LocalSignalingServer::Post(std::function<void()> task)
{
    m_thread.Post([alive = std::weak_ptr(m_lifetime), task = std::move(task)] {
        if (!alive.expired())
        {
            task();
        }
    });
}

}  // namespace mango::remote
