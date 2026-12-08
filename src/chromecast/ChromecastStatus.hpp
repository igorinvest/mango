#pragma once

#include <string>
#include <vector>

#include "CastPlaybackState.hpp"
#include "ChromecastDiscovery.hpp"

namespace mango
{

struct ChromecastPlaybackStatus
{
    CastPlaybackState state = CastPlaybackState::Unreachable;
    std::string appDisplayName;  // e.g. "YouTube"; empty when idle/unreachable

    // Populated only when a media session is loaded (Playing/Paused/Buffering).
    std::string mediaTitle;       // media.metadata.title, if the sender set one
    std::string contentUrl;       // media.contentId; a URL for browser/Default Media Receiver casts
    double currentTimeSeconds = 0.0;
    double durationSeconds = 0.0;

    // Set only for state Idle with a media session still loaded: why it
    // stopped — "FINISHED", "CANCELLED", "INTERRUPTED" or "ERROR". Short-
    // lived: the receiver soon drops the session.
    std::optional<IdleReason> idleReason;

    // True when contentUrl's host is one of this machine's addresses — i.e. the
    // TV is playing something served by this app, not an external source
    // (YouTube, another sender, ...).
    bool isFromThisServer = false;
};

// Asks a Chromecast directly, over its CastV2 (TLS) control channel, whether
// it's currently playing anything.
class ChromecastStatus
{
   public:
    // Connects to ipAddress:port, runs the CONNECT/GET_STATUS handshake
    // against the receiver and (if an app is running) its media namespace,
    // and returns what it learned. Blocks the calling thread for up to
    // `timeoutMs`.
    static ChromecastPlaybackStatus Query(const std::string& ipAddress, int port, int timeoutMs = 3000);

    // Queries every device in turn and prints a one-line summary for each.
    static void CheckAllAndPrint(const std::vector<ChromecastDevice>& devices, int timeoutMs = 3000);
};

}  // namespace mango
