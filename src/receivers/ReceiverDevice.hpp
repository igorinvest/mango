#pragma once

#include <string>
#include <vector>

#include "chromecast/ChromecastControl.hpp"
#include "pipeline/stream/profiles/PlaylistType.hpp"

namespace mango
{

// How Play reaches a receiver:
//   LoadUrl: this server starts the stream and the device loads its URL
//   (Chromecast).
//   AskPeer: a paired Mango is asked to play, and starts the stream itself.
enum class ReceiverStart
{
    LoadUrl,
    AskPeer
};

// A device the session can play on, as the Receiver that found it
// describes it. The session only reads it, and never looks at the kind
// to decide how to play.
struct ReceiverDevice
{
    // Unique across kinds, and remembered as the last used device:
    // "<ip>:<port>" for a Chromecast, "peer:<peerId>:<targetId>" for a
    // paired Mango's device.
    std::string receiverId;

    // The Receiver it belongs to: "chromecast" or "peer".
    std::string kind;
    std::string name;

    // Where the receiver reaches it; empty when receiverId is enough.
    std::string ipAddress;
    int port = 0;

    ReceiverStart start = ReceiverStart::LoadUrl;

    // The stream format it plays (LoadUrl only).
    PlaylistType playlist = PlaylistType::DASH;

    // Its entry in device-profiles.json; empty uses the default settings.
    std::string profileKey;
};

// One discovery. succeeded is false when the query couldn't be sent at all
// (no usable network interface), as opposed to finding nothing.
struct ReceiverDiscovery
{
    std::vector<ReceiverDevice> devices;
    bool succeeded = true;
};

// What Play sends a LoadUrl device.
struct ReceiverLoadRequest
{
    std::string contentUrl;
    PlaylistType playlist = PlaylistType::DASH;
    std::string title;
    std::string fastHash;

    // Every subtitle track the file has (see Engine::LoadCastDevice).
    std::vector<CastSubtitleTrackRef> subtitleTracks;
    int activeSubtitleTrackIndex = -1;
    double startTimeSeconds = 0.0;
};

}  // namespace mango
