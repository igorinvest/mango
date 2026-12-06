#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mango
{

// One of a client's devices this device's library can be pushed to: id "local" (its own player) or
// "chromecast:<id>"; kind "local" or "chromecast"; tv: it's the Mango TV
// app.
struct RemoteReceiverTarget
{
    std::string id;
    std::string kind;
    std::string name;
    bool tv = false;

    bool operator==(const RemoteReceiverTarget&) const = default;
};

// One paired device in RemoteState's clients (it plays this device's
// library on its TV) or sources (this device plays its library). The same
// device can be in both, with a link of its own in each. link:
// "disconnected", "connecting", "handshaking",
// "connected", "failed", "offline" (the peer's app isn't running),
// "notOnNetwork" (in "local" mode: the peer isn't seen on this network),
// "peerNeedsUpdate" or "updateRequired" (incompatible versions: show
// "<name> needs an update" or "Update Mango"). peerAppVersion is from the
// peer's last hello; pingMs the last `ping` round trip.
struct RemotePeerState
{
    std::string deviceId;
    std::string name;
    std::int64_t pairedAtUnixSeconds = 0;
    std::string link = "disconnected";
    std::string peerAppVersion;
    std::optional<std::int64_t> pingMs;

    // Sources only: the peer's library on this device, "none" (not
    // fetched yet), "loading", "ready" or "failed"; libraryCount its videos.
    std::string library = "none";
    int libraryCount = 0;

    // Sources only: this source may play videos on this device's TVs and
    // player (see RemoteStreaming::SetPushAllowed).
    bool pushAllowed = false;

    // Clients only: the devices of the client this one may push its
    // library's videos to, while its link is up. Empty when it doesn't
    // allow it, or runs an older Mango.
    std::vector<RemoteReceiverTarget> receiverTargets;
};

// A pairing in progress. The host's stage: "idle", "opening",
// "waitingForPeer" (show link as a QR code and as text until
// expiresAtUnixSeconds), "confirming". The client's: "idle", "joining",
// "confirming".
struct RemotePairingState
{
    std::string stage = "idle";
    std::string link;
    std::int64_t expiresAtUnixSeconds = 0;
};

// A Mango seen on this network (RemoteState's nearby), while remote
// streaming isn't off. name is "" unless it announces one: only while "Nearby
// devices" is open on some device. kind: "mac", "pc", "linux", "phone" or
// "tv"; a phone or a TV only plays, so it pairs one way. role:
// "source,client" for a desktop, "tv" for the TV app. paired: ""
// (not yet), "client" (it plays this device's library), "source" (this
// device plays its library) or "both". pairingOpen: its Nearby devices is
// open, so it takes a pairing request.
struct RemoteNearbyDevice
{
    std::string deviceId;
    std::string name;
    std::string kind;
    std::string role;
    std::string paired;
    bool pairingOpen = false;
};

// A pairing on the network. stage: "idle", "waiting" (the keys are being exchanged),
// "comparing" (show code with Pair and Cancel), "waitingForOther" (this
// side pressed Pair), "paired" or "failed" (error: "cancelled",
// "peerCancelled", "badCommitment", "badKey", "unexpected", "timeout",
// "unreachable", "busy"). isHost: this device's library is the one shared.
// startedHere: this device picked the other (false: the other asked).
struct RemoteLanPairingState
{
    std::string stage = "idle";
    std::string peerId;
    std::string peerName;
    std::string code;
    bool isHost = false;
    bool startedHere = false;
    std::string error;
};

// The latest message for the user. noticeId increases with each, so
// an app shows each one once. Codes: "paired" (peer), "pairingFailed"
// (reason; on the network also "lanCancelled": the codes didn't match or
// pairing was cancelled, and "lanUnreachable"), "settingsNotApplied" (peer,
// items), "remoteStreamStarted" (peer, file), "streamStoppedByPeer" (peer,
// file), "pushStarted" and "pushRefused" (peer, file, device). peer is the peer's name; items are
// codecs ("hevc"), presets ("4k") or field names the peer's older Mango
// didn't take.
struct RemoteNotice
{
    std::uint64_t noticeId = 0;
    std::string code;
    std::string peer;
    std::string reason;
    std::string file;
    std::vector<std::string> items;
    // "pushStarted", "pushRefused": the device it was for.
    std::string device;
};

// Everything RemoteStreaming::GetStateJson returns. mode: "off", "local"
// or "everywhere" (see RemoteMode). signaling: "off", "connecting" or
// "ready"; it stays "off" outside "everywhere". signalingConfigured is false
// when there's no signaling service URL (neither "remoteSignalingUrl" in
// settings.json nor the build's default), so signaling stays "off" and
// pairing by link can't work; it doesn't matter outside "everywhere".
// available is false when this device's key
// couldn't be made (nothing remote works then). streamingAllowed false:
// clients can't connect to this one (see
// RemoteStreaming::SetStreamingAllowed). clients play this device's
// library; sources are the devices whose libraries this one plays.
struct RemoteState
{
    std::string mode = "off";
    bool streamingAllowed = true;
    bool available = true;
    std::string signaling = "off";
    bool signalingConfigured = true;
    std::string deviceId;
    std::string deviceName;
    int protocol = 0;
    RemotePairingState hostPairing;
    RemotePairingState clientPairing;
    std::vector<RemotePeerState> clients;
    std::vector<RemotePeerState> sources;
    RemoteNotice notice;

    // Pairing on the network: nearbyOpen while this device's Nearby
    // devices list is open (RemoteStreaming::OpenNearbyPairing).
    bool nearbyOpen = false;
    std::vector<RemoteNearbyDevice> nearby;
    RemoteLanPairingState lanPairing;
};

}  // namespace mango
