#include "PeerReceiver.hpp"

#include <algorithm>

#include "common/ErrorCode.hpp"
#include "pipeline/stream/target/DeviceKind.hpp"
#include "remote/RemoteCore.hpp"
#include "remote/RemoteStreaming.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kKind = DeviceKind::Peer;
constexpr std::string_view kPrefix = "peer:";
constexpr std::size_t kPeerIdLength = 64;

// A peer's castStatus state as a TV's.
CastPlaybackState StateOf(remote::PushState state)
{
    switch (state)
    {
        case remote::PushState::Playing: return CastPlaybackState::Playing;
        case remote::PushState::Paused: return CastPlaybackState::Paused;
        case remote::PushState::Loading:
        case remote::PushState::Buffering: return CastPlaybackState::Buffering;
        case remote::PushState::Idle:
        case remote::PushState::Ended:
        case remote::PushState::Error: break;
    }
    return CastPlaybackState::Idle;
}

// Why a peer's playback ended, as a TV's idleReason.
IdleReason IdleReasonOf(remote::PushState state)
{
    switch (state)
    {
        case remote::PushState::Ended: return IdleReason::Finished;
        case remote::PushState::Error: return IdleReason::Error;
        case remote::PushState::Idle:
        case remote::PushState::Loading:
        case remote::PushState::Playing:
        case remote::PushState::Paused:
        case remote::PushState::Buffering: break;
    }
    return IdleReason::Cancelled;
}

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
    status.state = StateOf(message.state);
    if (status.state == CastPlaybackState::Idle)
    {
        status.idleReason = IdleReasonOf(message.state);
    }
    return status;
}

// "Mum's TV · Mum's PC"; B's own player is named after B.
ReceiverDevice ToDevice(const remote::PeerTarget& target)
{
    return ReceiverDevice{
        .receiverId = std::string(kPrefix) + target.peerId + ":" + target.target.id,
        .kind = std::string(kKind),
        .name = target.target.kind == DeviceKind::Local ? target.peerName : target.target.name + " · " + target.peerName,
        .ipAddress = {},
        .port = 0,
        .start = ReceiverStart::AskPeer,
        .playlist = PlaylistType::DASH,
        .profileKey = {},
    };
}

}  // namespace

PeerReceiver::PeerReceiver(RemoteStreaming& remote) : m_remote(remote) {}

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

remote::RemoteCore& PeerReceiver::Remote() { return m_remote.Core(); }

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
        return ErrorCode::TargetGone;
    }
    Remote().Targets().ClearStatus(id->peerId, id->targetId);
    const auto result = Remote().Push().Request(id->peerId, id->targetId, fastHash, startSeconds, tracks);
    return result.success ? std::string() : (result.error.empty() ? ErrorCode::Unknown : result.error);
}

CastPlaybackStatus PeerReceiver::QueryStatus(const ReceiverDevice& device)
{
    const auto id = Parse(device.receiverId);
    const auto message = id ? Remote().Targets().Status(id->peerId, id->targetId) : std::nullopt;
    if (!message)
    {
        CastPlaybackStatus none;
        none.state = CastPlaybackState::Idle;
        none.hasMediaInfo = false;
        return none;
    }
    return FromCastStatus(*message);
}

CastCommandResult PeerReceiver::Control(const ReceiverDevice& device, const std::string& action, double seconds)
{
    const auto id = Parse(device.receiverId);
    if (!id || !IsUp(id->peerId))
    {
        return CastCommandResult::Unreachable;
    }
    Remote().Push().Control(id->peerId, id->targetId, action, seconds);
    return CastCommandResult::Success;
}

CastCommandResult PeerReceiver::Play(const ReceiverDevice& device) { return Control(device, "play"); }

CastCommandResult PeerReceiver::Pause(const ReceiverDevice& device) { return Control(device, "pause"); }

CastCommandResult PeerReceiver::Stop(const ReceiverDevice& device) { return Control(device, "stop"); }

CastCommandResult PeerReceiver::Seek(const ReceiverDevice& device, double positionSeconds)
{
    return Control(device, "seek", positionSeconds);
}

CastCommandResult PeerReceiver::SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index)
{
    (void)fastHash;
    const auto id = Parse(device.receiverId);
    if (!id || !IsUp(id->peerId))
    {
        return CastCommandResult::Unreachable;
    }
    Remote().Push().SetSubtitle(id->peerId, id->targetId, index);
    return CastCommandResult::Success;
}

}  // namespace mango
