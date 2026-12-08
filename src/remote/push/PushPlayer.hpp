#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../RemoteState.hpp"
#include "PushState.hpp"
#include "pipeline/TrackRequest.hpp"

namespace mango::remote
{

// What a pushed playback looks like from B's session (see PushState
// for state).
struct PushPlayback
{
    std::string target;
    std::string entryId;
    PushState state = PushState::Idle;
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    int audioTrackId = -1;
    int subtitleTrackId = -1;
};

// What pushing needs from B's session: its devices, and Play as if B's user
// pressed it, marked as started by the peer. The engine implements it with
// the session (see Session::PlayForPeer); tests use a fake. Any thread.
class PushPlayer
{
   public:
    virtual ~PushPlayer() = default;

    // B's Chromecasts and its own player, if the app has one.
    virtual std::vector<RemoteReceiverTarget> Targets() = 0;

    // Plays entryId ("remote:<peer>:<fastHash>") on target from
    // startSeconds. done gets "" once the stream is handed to the device,
    // else the error ("busy", "targetGone", "unavailable" or a stream start
    // error). On any thread.
    virtual void Play(const std::string& peerId, const std::string& target, const std::string& entryId,
        double startSeconds, const TrackRequest& tracks, std::function<void(const std::string& error)> done) = 0;

    // Only on a playback peerId pushed: "play", "pause", "seek", "stop".
    virtual void Control(const std::string& peerId, const std::string& action, double seconds) = 0;
    virtual void SetSubtitle(const std::string& peerId, int subtitleTrackId) = 0;

    // peerId's pushed playback; std::nullopt once there's none (B's user
    // took it over, or it ended and something else started).
    virtual std::optional<PushPlayback> Playback(const std::string& peerId) = 0;
};

}  // namespace mango::remote
