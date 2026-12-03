#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../session/SessionThread.hpp"
#include "PushMessages.hpp"
#include "PushPlayer.hpp"

namespace mango::remote
{

// B's side of a push (see docs/scope/peer-push-scope.md): tells each of
// its sources what it may play on (ReceiverTargets), takes their
// castRequest, castControl and castSetSubtitle, runs B's own Play through
// the session (PushPlayer), and sends castStatus back. Only messages from
// sources get here (the pairing's direction), and only a source this
// device allows (PushPermission) gets targets or a playback.
//
// Lives on the remote thread; the player's answers are posted there.
class PushReceiver
{
   public:
    // How often targets and status are checked.
    static constexpr std::chrono::seconds kPollInterval{1};
    // Status goes at least this often while something plays.
    static constexpr std::chrono::seconds kStatusInterval{5};

    struct Callbacks
    {
        // Sends text to the source's link; false when it isn't up.
        std::function<bool(const std::string& peerId, const std::string& text)> send;
        std::function<bool(const std::string& peerId)> isAllowed;
        // "pushStarted" or "pushRefused", with the file's entryId and the
        // target's name.
        std::function<void(const std::string& code, const std::string& peerId, const std::string& entryId,
            const std::string& target)>
            onNotice;
    };

    PushReceiver(SessionThread& thread, Callbacks callbacks);
    ~PushReceiver();

    PushReceiver(const PushReceiver&) = delete;
    PushReceiver& operator=(const PushReceiver&) = delete;

    // Before the first message. Any thread.
    void SetPlayer(std::shared_ptr<PushPlayer> player);

    // false when type isn't one of this class's.
    bool HandleMessage(const std::string& peerId, const std::string& type, const std::string& text);

    void OnLinkUp(const std::string& peerId);
    void OnLinkDown(const std::string& peerId);

    // The source's permission changed: its targets go again (or empty).
    void OnPermissionChanged(const std::string& peerId);

   private:
    void Request(const std::string& peerId, const CastRequest& request);
    void Answer(const std::string& peerId, std::uint32_t requestId, const std::string& error);
    void Control(const std::string& peerId, const CastControl& control);
    void SetSubtitle(const std::string& peerId, const CastSetSubtitle& message);

    [[nodiscard]] std::vector<RemoteReceiverTarget> TargetsFor(const std::string& peerId);
    [[nodiscard]] bool HasTarget(const std::string& id);
    [[nodiscard]] std::string TargetName(const std::string& id);
    void SendTargets(const std::string& peerId, bool force);
    void SendStatuses();
    void SendStatus(const std::string& peerId);
    void Schedule();

    [[nodiscard]] std::shared_ptr<PushPlayer> Player() const;

    SessionThread& m_thread;
    Callbacks m_callbacks;

    mutable std::mutex m_playerMutex;
    std::shared_ptr<PushPlayer> m_player;

    // Sources whose link is up, with the targets they were last told.
    std::map<std::string, std::vector<RemoteReceiverTarget>> m_told;

    // Sources with a playback they pushed, and what they were last told.
    struct Pushed
    {
        std::string target;
        std::optional<CastStatusMessage> lastSent;
        std::chrono::steady_clock::time_point sentAt{};
    };
    std::map<std::string, Pushed> m_pushed;

    SessionThread::TimerId m_timer = 0;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};

}  // namespace mango::remote
