#pragma once

#include <mutex>

#include "remote/push/PushPlayer.hpp"

namespace mango
{

class Session;

// B's side of pushing: what a paired Mango pushes plays through this
// device's session, as its own user's Play would (see
// Session::PlayForPeer). Targets are the session's Chromecasts and the
// app's own player.
class EnginePushPlayer final : public remote::PushPlayer
{
   public:
    explicit EnginePushPlayer(Session& session);

    // Before the session goes: every call after this does nothing.
    void Detach();

    std::vector<RemoteReceiverTarget> Targets() override;
    void Play(const std::string& peerId, const std::string& target, const std::string& entryId, double startSeconds,
        const TrackRequest& tracks, std::function<void(const std::string& error)> done) override;
    void Control(const std::string& peerId, const std::string& action, double seconds) override;
    void SetSubtitle(const std::string& peerId, int subtitleTrackId) override;
    std::optional<remote::PushPlayback> Playback(const std::string& peerId) override;

   private:
    // Held during each call, so Detach waits for one that runs.
    std::mutex m_mutex;
    Session* m_session;
};

}  // namespace mango
