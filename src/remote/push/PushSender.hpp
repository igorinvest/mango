#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>

#include "PushMessages.hpp"
#include "pipeline/TrackRequest.hpp"
#include "threading/SessionThread.hpp"

namespace mango::remote
{

// A's side of a push: sends castRequest to a client and waits for its
// castRequestResult (matched by requestId), and sends castControl and
// castSetSubtitle. Only to clients: the pairing's direction.
//
// Request blocks its caller; messages are sent and read on the remote
// thread.
class PushSender
{
   public:
    // B starts its stream from A first, which may take a while.
    static constexpr std::chrono::seconds kRequestTimeout{120};

    struct Callbacks
    {
        // Remote thread; false when the link isn't up.
        std::function<bool(const std::string& peerId, const std::string& text)> send;
    };

    PushSender(SessionThread& thread, Callbacks callbacks);
    ~PushSender();

    PushSender(const PushSender&) = delete;
    PushSender& operator=(const PushSender&) = delete;

    // error: B's, or "peerOffline", "peerTimeout", "peerLinkLost".
    [[nodiscard]] CastRequestResult Request(const std::string& peerId, const std::string& target,
        const std::string& fastHash, double startSeconds, const TrackRequest& tracks);

    // Any thread.
    void Control(const std::string& peerId, const std::string& target, const std::string& action, double seconds);
    void SetSubtitle(const std::string& peerId, const std::string& target, int subtitleTrackId);

    // Remote thread.
    void HandleResult(const std::string& peerId, const std::string& text);
    void OnLinkDown(const std::string& peerId);
    void FailAll();

   private:
    struct Pending
    {
        std::string peerId;
        std::shared_ptr<std::promise<CastRequestResult>> result;
    };

    void Fail(std::uint32_t requestId, const std::string& error);
    void Send(const std::string& peerId, std::string text);

    SessionThread& m_thread;
    Callbacks m_callbacks;

    // Remote thread only.
    std::map<std::uint32_t, Pending> m_pending;
    std::uint32_t m_nextId = 1;

    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};

}  // namespace mango::remote
