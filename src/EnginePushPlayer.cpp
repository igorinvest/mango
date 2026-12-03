#include "EnginePushPlayer.hpp"

#include <glaze/glaze.hpp>

#include "session/Session.hpp"

namespace mango
{

EnginePushPlayer::EnginePushPlayer(Session& session) : m_session(&session) {}

void EnginePushPlayer::Detach()
{
    std::lock_guard lock(m_mutex);
    m_session = nullptr;
}

// A target's id is the session's receiverId, and a device's kind is its
// receiver's. A peer's own devices are never offered on.
std::vector<RemoteReceiverTarget> EnginePushPlayer::Targets()
{
    std::lock_guard lock(m_mutex);
    DevicesState devices;
    constexpr glz::opts lenient{.error_on_unknown_keys = false};
    if (!m_session || glz::read<lenient>(devices, m_session->GetPartJson(SessionPart::Devices)))
    {
        return {};
    }

    std::vector<RemoteReceiverTarget> targets;
    for (const auto& device : devices.devices)
    {
        if (device.kind == "peer")
        {
            continue;
        }
        const bool local = device.kind == "local" || device.kind == "airplay";
        targets.push_back(
            {.id = device.receiverId, .kind = local ? "local" : device.kind, .name = device.name, .tv = false});
    }
    return targets;
}

void EnginePushPlayer::Play(const std::string& peerId, const std::string& target, const std::string& entryId,
    double startSeconds, const TrackRequest& tracks, std::function<void(const std::string& error)> done)
{
    std::lock_guard lock(m_mutex);
    if (!m_session)
    {
        done("unavailable");
        return;
    }
    m_session->PlayForPeer(peerId, target, entryId, startSeconds, tracks, std::move(done));
}

void EnginePushPlayer::Control(const std::string& peerId, const std::string& action, double seconds)
{
    std::lock_guard lock(m_mutex);
    if (m_session)
    {
        m_session->ControlForPeer(peerId, action, seconds);
    }
}

void EnginePushPlayer::SetSubtitle(const std::string& peerId, int subtitleTrackId)
{
    std::lock_guard lock(m_mutex);
    if (m_session)
    {
        m_session->SetSubtitleForPeer(peerId, subtitleTrackId);
    }
}

std::optional<remote::PushPlayback> EnginePushPlayer::Playback(const std::string& peerId)
{
    std::lock_guard lock(m_mutex);
    const auto playback = m_session ? m_session->PeerPlayback(peerId) : std::nullopt;
    if (!playback)
    {
        return std::nullopt;
    }
    return remote::PushPlayback{.target = playback->receiverId,
        .entryId = playback->entryId,
        .state = playback->state,
        .positionSeconds = playback->positionSeconds,
        .durationSeconds = playback->durationSeconds,
        .audioTrackId = playback->audioTrackId,
        .subtitleTrackId = playback->subtitleTrackId};
}

}  // namespace mango
