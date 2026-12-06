#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../../session/SessionThread.hpp"

namespace rtc
{
class WebSocket;
}

namespace mango::remote
{

// One connection to a nearby Mango's local signaling server
// (ws://<ip>:<port>/), for sending to it. What comes back on it is handed
// on too: the other side may answer on the connection it got. Messages
// sent before it opens wait for it.
//
// Lives on thread: every method is called there, and every callback runs
// there.
class LocalSignalingClient
{
   public:
    struct Callbacks
    {
        std::function<void(const std::string& type, const std::string& text)> onMessage;
        // Closed or failed: it's not reopened.
        std::function<void()> onClosed;
        // It never opened: what was waiting for it, in order. Called
        // before onClosed.
        std::function<void(std::vector<std::string> texts)> onUndelivered;
    };

    LocalSignalingClient(SessionThread& thread, std::string url, Callbacks callbacks);
    ~LocalSignalingClient();

    LocalSignalingClient(const LocalSignalingClient&) = delete;
    LocalSignalingClient& operator=(const LocalSignalingClient&) = delete;

    void Open();
    void Close();

    // false once closed.
    bool Send(const std::string& text);

    [[nodiscard]] const std::string& Url() const { return m_url; }
    [[nodiscard]] bool IsClosed() const { return m_closed; }

   private:
    void OnOpen();
    void OnText(const std::string& text);
    void OnClosed();
    void Post(std::function<void()> task);

    SessionThread& m_thread;
    const std::string m_url;
    Callbacks m_callbacks;
    std::shared_ptr<rtc::WebSocket> m_socket;
    std::vector<std::string> m_waiting;
    bool m_open = false;
    bool m_closed = false;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};

}  // namespace mango::remote
