#include "PeerReceiver.hpp"

#include <algorithm>

#include "remote/RemoteCore.hpp"
#include "remote/RemoteStreaming.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kKind = "peer";
constexpr std::string_view kPrefix = "peer:";
constexpr std::size_t kPeerIdLength = 64;

// castStatus as the end detector reads a TV's.
CastPlaybackStatus FromCastStatus(const remote::CastStatusMessage& message)
{
    CastPlaybackStatus status;
    status.currentTimeSeconds = message.positionSeconds;
    status.durationSeconds = message.durationSeconds;
    status.tvDurationSeconds = message.durationSeconds;
    status.isFromThisServer = true;
    status.hasMediaInfo = true;
    status.fastHash = message.fastHash;
    const auto& state = message.state;
    if (state == "playing")
    {
        status.state = "Playing";
    }
    else if (state == "paused")
    {
        status.state = "Paused";
    }
    else if (state == "buffering" || state == "loading")
    {
        status.state = "Buffering";
    }
    else
    {
        status.state = "Idle";
        status.idleReason = state == "ended" ? "FINISHED" : (state == "error" ? "ERROR" : "CANCELLED");
    }
    return status;
}

// "Mum's TV · Mum's PC"; B's own player is named after B.
ReceiverDevice ToDevice(const remote::PeerTarget& target)
{
    return ReceiverDevice{
        .receiverId = std::string(kPrefix) + target.peerId + ":" + target.target.id,
        .kind = std::string(kKind),
        .name = target.target.kind == "local" ? target.peerName : target.target.name + " · " + target.peerName,
        .ipAddress = {},
        .port = 0,
        .start = ReceiverStart::AskPeer,
        .playlist = PlaylistType::DASH,
        .profileKey = {},
    };
}

}  // namespace

PeerReceiver::PeerReceiver(Engine& engine) : m_engine(engine) {}

std::string_view PeerReceiver::Kind() const { return kKind; }

// "peer:<64-character peerId>:<targetId>".
std::optional<PeerReceiver::TargetId> PeerReceiver::Parse(const std::string& receiverId)
{
    if (!receiverId.starts_with(kPrefix) || receiverId.size() <= kPrefix.size() + kPeerIdLength + 1 ||
        receiverId[kPrefix.size() + kPeerIdLength] != ':')
    {
        return std::nullopt;
    }
    return TargetId{receiverId.substr(kPrefix.size(), kPeerIdLength), receiverId.substr(kPrefix.size() + kPeerIdLength + 1)};
}

std::optional<std::string> PeerReceiver::PeerIdOf(const std::string& receiverId)
{
    const auto id = Parse(receiverId);
    return id ? std::optional(id->peerId) : std::nullopt;
}

remote::RemoteCore& PeerReceiver::Remote() { return m_engine.GetRemote().Core(); }

bool PeerReceiver::IsUp(const std::string& peerId)
{
    const auto targets = Remote().Targets().All();
    return std::ranges::any_of(targets, [&](const remote::PeerTarget& target) { return target.peerId == peerId; });
}

ReceiverDiscovery PeerReceiver::Discover()
{
    ReceiverDiscovery discovery;
    for (const auto& target : Remote().Targets().All())
    {
        discovery.devices.push_back(ToDevice(target));
    }
    return discovery;
}

std::string PeerReceiver::AskToPlay(
    const ReceiverDevice& device, const std::string& fastHash, double startSeconds, const TrackRequest& tracks)
{
    const auto id = Parse(device.receiverId);
    if (!id)
    {
        return "targetGone";
    }
    Remote().Targets().ClearStatus(id->peerId, id->targetId);
    const auto result = Remote().Push().Request(id->peerId, id->targetId, fastHash, startSeconds, tracks);
    return result.success ? std::string() : (result.error.empty() ? "unknown" : result.error);
}

CastPlaybackStatus PeerReceiver::QueryStatus(const ReceiverDevice& device)
{
    const auto id = Parse(device.receiverId);
    const auto message = id ? Remote().Targets().Status(id->peerId, id->targetId) : std::nullopt;
    if (!message)
    {
        CastPlaybackStatus none;
        none.state = "Idle";
        none.hasMediaInfo = false;
        return none;
    }
    return FromCastStatus(*message);
}

std::string PeerReceiver::Control(const ReceiverDevice& device, const std::string& action, double seconds)
{
    const auto id = Parse(device.receiverId);
    if (!id || !IsUp(id->peerId))
    {
        return "Unreachable";
    }
    Remote().Push().Control(id->peerId, id->targetId, action, seconds);
    return "Success";
}

std::string PeerReceiver::Play(const ReceiverDevice& device) { return Control(device, "play"); }

std::string PeerReceiver::Pause(const ReceiverDevice& device) { return Control(device, "pause"); }

std::string PeerReceiver::Stop(const ReceiverDevice& device) { return Control(device, "stop"); }

std::string PeerReceiver::Seek(const ReceiverDevice& device, double positionSeconds)
{
    return Control(device, "seek", positionSeconds);
}

std::string PeerReceiver::SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index)
{
    (void)fastHash;
    const auto id = Parse(device.receiverId);
    if (!id || !IsUp(id->peerId))
    {
        return "Unreachable";
    }
    Remote().Push().SetSubtitle(id->peerId, id->targetId, index);
    return "Success";
}

}  // namespace mango
