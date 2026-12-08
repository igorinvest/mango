// SessionCore's pushing half: on A,
// a paired Mango's devices in the device list, played on by asking that
// Mango; on B, a paired Mango's push run as this side's own Play.

#include <algorithm>
#include <format>

#include "common/ErrorCode.hpp"
#include "log/Log.hpp"
#include "session/SessionCore.hpp"

namespace mango
{

namespace
{

// The TV's status as a pushed playback's state.
remote::PushState PushStateOf(const CastPlaybackStatus& status)
{
    using remote::PushState;
    switch (status.state)
    {
        case CastPlaybackState::Playing: return PushState::Playing;
        case CastPlaybackState::Paused: return PushState::Paused;
        case CastPlaybackState::Buffering: return PushState::Buffering;
        case CastPlaybackState::Unreachable: return PushState::Error;
        case CastPlaybackState::Idle:
        case CastPlaybackState::Active: break;
    }
    if (status.idleReason == IdleReason::Finished)
    {
        return PushState::Ended;
    }
    return status.idleReason == IdleReason::Error ? PushState::Error : PushState::Idle;
}

}  // namespace

// ---- On A: a paired Mango's devices -------------------------------------------

void SessionCore::RefreshPeerDevices()
{
    auto devices = m_backend->PeerTargetDevices();
    const auto same = [](const ReceiverDevice& a, const ReceiverDevice& b) {
        return a.receiverId == b.receiverId && a.name == b.name;
    };
    if (std::ranges::equal(devices, m_peerDevices, same))
    {
        return;
    }
    Log::Info(LogCategory::UI, "paired Mangos' devices {} → {}", m_peerDevices.size(), devices.size());
    m_peerDevices = std::move(devices);
    KeepOrPickSelection();
    PublishDevices();
}

// The peer starts the stream itself, with its own format settings, and
// reports back: this side only asks.
void SessionCore::PushToPeer(const ReceiverDevice& device, const LibraryEntry& entry, const TrackRequest& tracks,
    StartIntent intent, std::optional<double> startSeconds)
{
    if (m_loading)
    {
        Log::Info(LogCategory::UI, "push of {} ignored: one is in flight", entry.fastHash);
        return;
    }

    const auto live = LivePosition(entry.fastHash);
    if (intent == StartIntent::SubtitleInPlace && live && tracks.subtitleTrackId)
    {
        SwitchPeerSubtitle(device, entry, *tracks.subtitleTrackId);
        return;
    }

    const auto start = startSeconds.value_or(StartPosition(entry, intent, live));
    m_playing = Playing{entry.fastHash, tracks.audioTrackId.value_or(entry.defaultAudioTrackId),
        tracks.subtitleTrackId.value_or(entry.defaultSubtitleTrackId), device.kind};
    m_autoplay.StreamStarted(entry.fastHash);
    m_picks.Clear(entry.fastHash);
    m_loading = true;
    Log::Info(LogCategory::UI, "push {} to {} from {:.1f}", entry.title, device.name, start);
    PublishLibrary();
    PublishAutoplay();
    PublishNowPlaying();

    m_commandWorker.Run([this, device, fastHash = entry.fastHash, start, tracks] {
        const auto error = m_backend->AskToPlay(device, fastHash, start, tracks);
        Post([this, fastHash, error] { OnPushed(fastHash, error); });
    });
}

void SessionCore::SwitchPeerSubtitle(const ReceiverDevice& device, const LibraryEntry& entry, int subtitleTrackId)
{
    m_playing.subtitleTrackId = subtitleTrackId;
    RunCommand(device, [this, fastHash = entry.fastHash, subtitleTrackId](const ReceiverDevice& target) {
        return m_backend->SetSubtitleTrack(target, fastHash, subtitleTrackId);
    });
}

void SessionCore::OnPushed(const std::string& fastHash, const std::string& error)
{
    m_loading = false;
    if (!error.empty())
    {
        const auto name = SelectedDeviceName();
        Log::Warning(LogCategory::UI, "push of {} to {} failed: {}", fastHash, name, error);
        if (error == ErrorCode::Busy)
        {
            ShowNotice(NoticeCode::PushBusy, {{"device", name}}, fastHash);
        }
        else if (error == ErrorCode::NotAllowed)
        {
            ShowNotice(NoticeCode::PushNotAllowed, {{"device", name}}, fastHash);
        }
        else
        {
            auto params = TitleParams(fastHash);
            params["error"] = error;
            ShowNotice(NoticeCode::StreamStartFailed, std::move(params), fastHash);
        }
        HandleStreamStartFailure(fastHash, error);
    }
    m_tracker.QueryNow();
    PublishNowPlaying();
}

// ---- On B: a paired Mango's push ------------------------------------------------

// Something this side's user (or another peer) started still plays.
bool SessionCore::IsBusyFor(const std::string& peerId) const
{
    if (m_push && m_push->peerId != peerId)
    {
        return true;
    }
    if (m_push)
    {
        return false;
    }
    if (m_starter.IsStarting() || m_loading || !m_local.url.empty())
    {
        return true;
    }
    const auto& status = m_tracker.Status();
    return !m_playing.fastHash.empty() && status && status->isFromThisServer && PlaybackTracker::IsControllable(*status);
}

void SessionCore::PlayForPeer(const std::string& peerId, const std::string& receiverId, const std::string& entryId,
    double startSeconds, const TrackRequest& tracks, std::function<void(const std::string& error)> done)
{
    const auto* entry = FindEntry(entryId);
    if (!std::ranges::contains(Receivers(), receiverId, &SessionDevice::receiverId))
    {
        done(ErrorCode::TargetGone);
        return;
    }
    if (entry == nullptr)
    {
        done(ErrorCode::Unavailable);
        return;
    }
    if (IsBusyFor(peerId))
    {
        Log::Info(LogCategory::UI, "push of {} to {} refused: something else plays", entryId, receiverId);
        done(ErrorCode::Busy);
        return;
    }

    Log::Info(LogCategory::UI, "push from {}: {} on {} from {:.1f}", peerId.substr(0, 8), entry->title, receiverId,
        startSeconds);
    m_push = Push{.peerId = peerId, .receiverId = receiverId, .entryId = entryId, .done = std::move(done)};
    CancelCountdown();
    ApplySelection(receiverId);

    // No playlist here: the peer owns the folder and runs autoplay.
    const auto played = *entry;
    if (!StartStream(played, tracks, StartIntent::FreshPlay, startSeconds))
    {
        FinishPush(entryId, ErrorCode::Busy);
        m_push.reset();
        return;
    }
    RequestPlaylist(entryId, "", false);
    UpdatePushSnapshot();
}

// The stream reached the device, or didn't.
void SessionCore::FinishPush(const std::string& fastHash, const std::string& error)
{
    if (!m_push || m_push->entryId != fastHash || !m_push->done)
    {
        return;
    }
    auto done = std::exchange(m_push->done, nullptr);
    done(error);
    if (!error.empty())
    {
        m_push.reset();
        UpdatePushSnapshot();
    }
}

void SessionCore::ControlForPeer(const std::string& peerId, const std::string& action, double seconds)
{
    if (!m_push || m_push->peerId != peerId)
    {
        return;
    }
    Log::Info(LogCategory::UI, "{} from {} on its push", action, peerId.substr(0, 8));
    if (IsLocalTarget(m_playing.target))
    {
        SendLocalCommand(action, seconds);
        return;
    }

    const auto& status = m_tracker.Status();
    const bool playing = status && status->state == CastPlaybackState::Playing;
    if (action == "seek")
    {
        Seek(seconds);
    }
    else if (action == "stop")
    {
        Stop();
    }
    else if ((action == "pause" && playing) || (action == "play" && !playing))
    {
        PlayPause();
    }
}

void SessionCore::SetSubtitleForPeer(const std::string& peerId, int subtitleTrackId)
{
    if (m_push && m_push->peerId == peerId)
    {
        SelectSubtitleTrack(subtitleTrackId);
    }
}

// The app's own player can't be reached from here: it applies the command
// from the now playing part.
void SessionCore::SendLocalCommand(const std::string& action, double seconds)
{
    ++m_local.commandId;
    m_local.command = action;
    m_local.commandSeconds = seconds;
    PublishNowPlaying();
}

void SessionCore::TakeOverFromPeer()
{
    if (!m_push)
    {
        return;
    }
    Log::Info(LogCategory::UI, "this side took over {}'s push", m_push->peerId.substr(0, 8));
    FinishPush(m_push->entryId, ErrorCode::Busy);
    m_push.reset();
    UpdatePushSnapshot();
}

remote::PushState SessionCore::PushedState() const
{
    using remote::PushState;
    if (m_starter.IsStarting() || m_loading)
    {
        return PushState::Loading;
    }
    if (const auto& status = m_tracker.Status())
    {
        return PushStateOf(*status);
    }
    if (!m_local.url.empty())
    {
        return m_local.ended ? PushState::Ended : PushState::Playing;
    }
    return PushState::Idle;
}

// Called from PublishNowPlaying. A push whose file no longer plays here
// (the user started another) is over.
void SessionCore::UpdatePushSnapshot()
{
    if (m_push && !m_push->done && m_playing.fastHash != m_push->entryId)
    {
        m_push.reset();
    }

    std::optional<PushedPlayback> snapshot;
    if (m_push)
    {
        const auto state = BuildNowPlaying();
        snapshot = PushedPlayback{.receiverId = m_push->receiverId,
            .entryId = m_push->entryId,
            .state = PushedState(),
            .positionSeconds = state.positionSeconds,
            .durationSeconds = state.durationSeconds,
            .audioTrackId = state.audioTrackId,
            .subtitleTrackId = state.subtitleTrackId};
    }

    std::lock_guard lock(m_pushMutex);
    m_pushSnapshotPeer = m_push ? m_push->peerId : std::string();
    m_pushSnapshot = std::move(snapshot);
}

std::optional<PushedPlayback> SessionCore::PeerPlayback(const std::string& peerId) const
{
    std::lock_guard lock(m_pushMutex);
    return m_pushSnapshotPeer == peerId ? m_pushSnapshot : std::nullopt;
}

}  // namespace mango
