#pragma once

#include <optional>
#include <string>
#include <vector>

#include "chromecast/CastPlaybackState.hpp"

namespace mango
{

// A single Chromecast (Google Cast) receiver found via network discovery.
// AirPlay discovery isn't implemented yet.
struct CastDevice
{
    std::string name;
    std::string ipAddress;
    int port = 0;

    // The TV's TXT "id", stable across renames and IP changes; empty when
    // it doesn't send one. Picks its entry in device-profiles.json.
    std::string castId;
};

// Result of one DiscoverCastDevices call. `succeeded` is false when the
// mDNS query itself couldn't be sent (e.g. no usable network interface) -
// distinct from a query that went out fine but simply found no receivers,
// which is `succeeded == true` with an empty `devices`. Native UIs use this
// to show a real discovery-failed error instead of "no devices found".
struct CastDiscoveryResult
{
    std::vector<CastDevice> devices;
    bool succeeded = true;
};

// Snapshot of a Chromecast's current playback, for display in a native UI.
// state is written to JSON by name: "Unreachable"/"Idle"/"Active"/
// "Buffering"/"Playing"/"Paused". isFromThis
// Server tells the UI whether this process's own library/track data applies
// to what's playing — when false (another server on the network started the
// cast), audio/subtitle track info genuinely isn't available here, since
// track state lives in whichever process's StreamPipeline is actually
// serving the content.
struct CastPlaybackStatus
{
    CastPlaybackState state = CastPlaybackState::Unreachable;
    std::string appDisplayName;
    std::string mediaTitle;
    double currentTimeSeconds = 0.0;
    double durationSeconds = 0.0;

    // The duration as the receiver itself reports it, before durationSeconds
    // swaps in the library's (see FinishedConversionDuration): -1 while it
    // treats the stream as live, 0 with no media. Diagnostics only — shows
    // whether the TV picked up the final manifest.
    double tvDurationSeconds = 0.0;
    bool isFromThisServer = false;

    // False when the receiver's status left out which media it plays (it
    // does mid-seek): isFromThisServer then says nothing about the content.
    bool hasMediaInfo = true;

    // The library file the TV is playing, looked up from the stream ID in
    // its URL (".../stream/<streamId>/..."), so an app relaunched
    // mid-playback can pick the session back up. Empty unless
    // isFromThisServer and that stream is still the current one.
    std::string fastHash;

    // With state "Idle" while a media session is still loaded: why it
    // stopped, in JSON "FINISHED", "CANCELLED", "INTERRUPTED" or "ERROR".
    // Left out otherwise. Pass the whole status to
    // Engine::ClassifyCastPlaybackEnd rather than reading this directly.
    std::optional<IdleReason> idleReason;
};

}  // namespace mango
