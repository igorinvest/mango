#include "LocalSignalingClient.hpp"

#include <rtc/rtc.hpp>

#include "../../log/Log.hpp"
#include "../signaling/SignalingMessages.hpp"
#include "LocalSignalingServer.hpp"

namespace mango::remote
{

namespace
{

constexpr std::chrono::seconds kConnectTimeout{5};

// Bounds what waits for a connection that never opens.
constexpr std::size_t kMaxWaiting = 16;

}  // namespace

LocalSignalingClient::LocalSignalingClient(SessionThread& thread, std::string url, Callbacks callbacks)
    : m_thread(thread), m_url(std::move(url)), m_callbacks(std::move(callbacks))
{
}

LocalSignalingClient::~LocalSignalingClient() { Close(); }

void LocalSignalingClient::Open()
{
    if (m_socket || m_closed)
    {
        return;
    }

    rtc::WebSocket::Configuration configuration;
    configuration.connectionTimeout = std::chrono::milliseconds(kConnectTimeout);
    configuration.pingInterval = std::chrono::milliseconds(0);
    configuration.maxMessageSize = LocalSignalingServer::kMaxMessageBytes;
    m_socket = std::make_shared<rtc::WebSocket>(configuration);

    const auto alive = std::weak_ptr(m_lifetime);
    m_socket->onOpen([this, alive] {
        if (!alive.expired())
        {
            Post([this] { OnOpen(); });
        }
    });
    m_socket->onMessage([this, alive](rtc::message_variant message) {
        if (auto* text = std::get_if<std::string>(&message); text && !alive.expired())
        {
            Post([this, text = std::move(*text)] { OnText(text); });
        }
    });
    m_socket->onClosed([this, alive] {
        if (!alive.expired())
        {
            Post([this] { OnClosed(); });
        }
    });
    m_socket->onError([this, alive](std::string error) {
        if (!alive.expired())
        {
            Post([this, error = std::move(error)] {
                Log::Info(LogCategory::Remote, "local signaling: {}: {}", m_url, error);
                OnClosed();
            });
        }
    });

    try
    {
        m_socket->open(m_url);
    }
    catch (const std::exception& error)
    {
        Log::Info(LogCategory::Remote, "local signaling: can't open {}: {}", m_url, error.what());
        OnClosed();
    }
}

void LocalSignalingClient::Close()
{
    m_lifetime.reset();
    m_closed = true;
    m_waiting.clear();
    if (!m_socket)
    {
        return;
    }
    auto socket = std::move(m_socket);
    socket->resetCallbacks();
    try
    {
        socket->close();
    }
    catch (const std::exception&)
    {
        // Closing a socket that never opened can throw; it's gone either way.
    }
}

bool LocalSignalingClient::Send(const std::string& text)
{
    if (m_closed)
    {
        return false;
    }
    if (!m_open)
    {
        if (m_waiting.size() >= kMaxWaiting)
        {
            return false;
        }
        m_waiting.push_back(text);
        Open();
        return true;
    }
    try
    {
        return m_socket->send(text);
    }
    catch (const std::exception&)
    {
        return false;
    }
}

void LocalSignalingClient::OnOpen()
{
    m_open = true;
    for (const auto& text : std::exchange(m_waiting, {}))
    {
        Send(text);
    }
}

void LocalSignalingClient::OnText(const std::string& text)
{
    const auto envelope = signaling::Read<signaling::Envelope>(text);
    if (envelope && LocalSignalingServer::IsKnownType(envelope->type) && text.size() <= LocalSignalingServer::kMaxMessageBytes &&
        m_callbacks.onMessage)
    {
        m_callbacks.onMessage(envelope->type, text);
    }
}

void LocalSignalingClient::OnClosed()
{
    if (m_closed)
    {
        return;
    }
    m_closed = true;
    m_open = false;
    if (auto waiting = std::exchange(m_waiting, {}); !waiting.empty() && m_callbacks.onUndelivered)
    {
        m_callbacks.onUndelivered(std::move(waiting));
    }
    if (m_callbacks.onClosed)
    {
        m_callbacks.onClosed();
    }
}

void LocalSignalingClient::Post(std::function<void()> task)
{
    m_thread.Post([alive = std::weak_ptr(m_lifetime), task = std::move(task)] {
        if (!alive.expired())
        {
            task();
        }
    });
}

}  // namespace mango::remote
