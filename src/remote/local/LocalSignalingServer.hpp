#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "../../session/SessionThread.hpp"

namespace rtc
{
class WebSocket;
class WebSocketServer;
}  // namespace rtc

namespace mango::remote
{

// This Mango's local signaling: a WebSocket server on its LAN address, at
// the port it's given or one of the next few, else one the system picks
// (announced over mDNS), that carries what the
// service would relay — signed signals and pairing steps (see
// LocalMessages.hpp). The socket isn't trusted; it only has limits:
// messages up to 64 KB, at most 8 connections, only the known types, and a
// connection that sends nothing valid within 10 seconds is closed. Listens
// only while remote streaming is on.
//
// Lives on thread: every method is called there, and every callback runs
// there.
class LocalSignalingServer
{
   public:
    static constexpr std::size_t kMaxMessageBytes = 64 * 1024;
    static constexpr std::size_t kMaxConnections = 8;
    static constexpr std::chrono::seconds kFirstMessageTimeout{10};

    using ConnectionId = std::uint64_t;

    struct Callbacks
    {
        // A message of a known type; return whether it was valid. A
        // connection with a valid one stays open.
        std::function<bool(ConnectionId connection, const std::string& type, const std::string& text)> onMessage;
        std::function<void(ConnectionId connection)> onClosed;
    };

    LocalSignalingServer(SessionThread& thread, Callbacks callbacks);
    ~LocalSignalingServer();

    LocalSignalingServer(const LocalSignalingServer&) = delete;
    LocalSignalingServer& operator=(const LocalSignalingServer&) = delete;

    // false when it can't listen there. On port, else (0, or taken) on
    // one the system picks.
    bool Start(const std::string& bindAddress, std::uint16_t port = 0);
    void Stop();

    [[nodiscard]] bool IsListening() const { return m_server != nullptr; }
    [[nodiscard]] std::uint16_t Port() const { return m_port; }
    [[nodiscard]] std::size_t ConnectionCount() const { return m_connections.size(); }

    bool Send(ConnectionId connection, const std::string& text);

    // "signal" and "lanPair".
    [[nodiscard]] static bool IsKnownType(const std::string& type);

   private:
    struct Connection
    {
        std::shared_ptr<rtc::WebSocket> socket;
        bool valid = false;
        SessionThread::TimerId timer = 0;
    };

    [[nodiscard]] bool Listen(const std::string& bindAddress, std::uint16_t port);
    void OnClient(ConnectionId id, std::shared_ptr<rtc::WebSocket> socket);
    void Watch(ConnectionId id, const std::shared_ptr<rtc::WebSocket>& socket);
    void OnText(ConnectionId id, const std::string& text);
    void OnClosed(ConnectionId id);
    void Close(ConnectionId id);
    void Post(std::function<void()> task);

    SessionThread& m_thread;
    Callbacks m_callbacks;
    std::unique_ptr<rtc::WebSocketServer> m_server;
    std::uint16_t m_port = 0;
    std::map<ConnectionId, Connection> m_connections;
    std::atomic<ConnectionId> m_nextId{1};

    // Posted tasks hold it weakly: dropped once this is gone or stopped.
    std::shared_ptr<int> m_lifetime;
};

}  // namespace mango::remote
