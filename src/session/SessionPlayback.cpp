// SessionCore's playback half: starting a stream and handing it to a player,
// cast commands, the TV's status and folder autoplay. Ported from the apps
// (ContentView.swift, MainWindow.xaml.cs).

#include <format>

#include "common/ErrorCode.hpp"
#include "log/Log.hpp"
#include "media/MediaJob.hpp"
#include "pipeline/stream/target/DeviceKind.hpp"
#include "session/SessionCore.hpp"

namespace mango
{

namespace
{

std::string DescribeSubtitle(int index) { return index >= 0 ? std::to_string(index) : "off"; }

std::string AfterPrefix(const std::string& text, std::string_view prefix)
{
    return text.starts_with(prefix) ? text.substr(prefix.size()) : text;
}

// Where a stream for device plays, for its folder: a Chromecast by its TXT
// id (its IP without one), a DLNA TV by its UDN.
StreamDevice StreamDeviceOf(const ReceiverDevice& device)
{
    if (device.kind == DeviceKind::Chromecast)
    {
        const auto castId = AfterPrefix(device.profileKey, "chromecast:");
        return {.kind = device.kind, .id = castId.empty() ? device.ipAddress : castId, .name = device.name};
    }
    if (device.kind == DeviceKind::Dlna)
    {
        return {.kind = device.kind, .id = AfterPrefix(device.receiverId, "dlna:"), .name = device.name};
    }
    return {.kind = device.kind, .id = device.receiverId, .name = device.name};
}

// A request's tracks for the log: "auto" for a kind the engine picks.
std::string DescribeTracks(const TrackRequest& tracks)
{
    return std::format("audio={} subtitle={}", tracks.audioTrackId ? std::to_string(*tracks.audioTrackId) : "auto",
        tracks.subtitleTrackId ? DescribeSubtitle(*tracks.subtitleTrackId) : "auto");
}

}  // namespace

// ---- Starting --------------------------------------------------------------

void SessionCore::Play(const std::string& fastHash, const std::string& sectionId,
    std::optional<double> startSeconds, const TrackRequest& chosen)
{
    const auto* entry = FindEntry(fastHash);
    if (entry == nullptr)
    {
        Log::Warning(LogCategory::UI, "Play {}: not in the library", fastHash);
        return;
    }

    const auto tracks = ChosenTracks(fastHash, chosen);
    Log::Info(LogCategory::UI, "Play {} ({}, section {}) {} resume={:.1f}", entry->title, fastHash,
        sectionId.empty() ? "none" : sectionId, DescribeTracks(tracks), entry->resumeStartSeconds);

    // A copy: the library may be refreshed while the stream starts.
    const auto played = *entry;
    if (StartStream(played, tracks, StartIntent::FreshPlay, startSeconds))
    {
        RequestPlaylist(fastHash, sectionId, false);
    }
}

// A card's track menu only switches the stream when that file is already
// what the TV plays; otherwise it's kept as a pending pick for Play, so
// browsing tracks never starts a player. The menu sends both kinds: the one
// that differs from what the card shows is the one picked.
void SessionCore::SelectTracks(const std::string& fastHash, int audioTrackId, int subtitleTrackId)
{
    const auto* entry = FindEntry(fastHash);
    if (entry == nullptr)
    {
        return;
    }

    const auto shown = ShownTracks(*entry);
    if (audioTrackId != shown.audioTrackId)
    {
        m_picks.Pick(fastHash, TrackKind::audio, audioTrackId);
    }
    if (subtitleTrackId != shown.subtitleTrackId)
    {
        m_picks.Pick(fastHash, TrackKind::subtitle, subtitleTrackId);
    }
    PublishLibrary();

    if (!LivePosition(fastHash))
    {
        Log::Info(LogCategory::UI, "tracks remembered for {}, not applied: not playing on the TV", fastHash);
        return;
    }

    // The kind not changed was already in effect: both go as chosen.
    const auto intent = audioTrackId != m_playing.audioTrackId ? StartIntent::TrackChange : StartIntent::SubtitleInPlace;
    StartStream(LibraryEntry(*entry), TrackRequest{audioTrackId, subtitleTrackId}, intent);
}

void SessionCore::SelectAudioTrack(int audioTrackId)
{
    const auto* entry = FindEntry(m_playing.fastHash);
    if (entry == nullptr)
    {
        return;
    }

    Log::Info(LogCategory::UI, "audio track {} → {} for {}, restart from 0", m_playing.audioTrackId, audioTrackId,
        entry->fastHash);
    StartStream(LibraryEntry(*entry), TrackRequest{audioTrackId, m_playing.subtitleTrackId}, StartIntent::TrackChange);
}

void SessionCore::SelectSubtitleTrack(int subtitleTrackId)
{
    const auto* entry = FindEntry(m_playing.fastHash);
    if (entry == nullptr)
    {
        return;
    }

    Log::Info(LogCategory::UI, "subtitle track {} → {} for {}", DescribeSubtitle(m_playing.subtitleTrackId),
        DescribeSubtitle(subtitleTrackId), entry->fastHash);
    StartStream(
        LibraryEntry(*entry), TrackRequest{m_playing.audioTrackId, subtitleTrackId}, StartIntent::SubtitleInPlace);
}

// ---- Track picks -----------------------------------------------------------

TrackRequest SessionCore::ChosenTracks(const std::string& fastHash, const TrackRequest& chosen) const
{
    const auto pending = m_picks.Find(fastHash).value_or(TrackRequest{});
    return TrackRequest{.audioTrackId = chosen.audioTrackId ? chosen.audioTrackId : pending.audioTrackId,
        .subtitleTrackId = chosen.subtitleTrackId ? chosen.subtitleTrackId : pending.subtitleTrackId};
}

TrackChoice SessionCore::ShownTracks(const LibraryEntry& entry) const
{
    const auto pending = m_picks.Find(entry.fastHash).value_or(TrackRequest{});
    return TrackChoice{entry.fastHash, pending.audioTrackId.value_or(entry.defaultAudioTrackId),
        pending.subtitleTrackId.value_or(entry.defaultSubtitleTrackId)};
}

std::vector<TrackChoice> SessionCore::BuildTrackChoices() const
{
    std::vector<TrackChoice> choices;
    for (const auto& [fastHash, picks] : m_picks.All())
    {
        if (const auto* entry = FindEntry(fastHash))
        {
            choices.push_back(ShownTracks(*entry));
        }
    }
    return choices;
}

// ---- Starting, continued -----------------------------------------------------

// Returns false when the request was ignored: another start is running, or
// the server isn't.
bool SessionCore::StartStream(
    const LibraryEntry& entry, const TrackRequest& tracks, StartIntent intent, std::optional<double> startSeconds)
{
    // A paired Mango's device: that Mango starts the stream.
    const auto device = SelectedDevice();
    if (device && device->start == ReceiverStart::AskPeer)
    {
        PushToPeer(*device, entry, tracks, intent, startSeconds);
        return true;
    }
    if (m_starter.IsStarting() || !m_backend->GetStatus().isRunning)
    {
        Log::Info(LogCategory::UI, "Play {} ignored: {}", entry.fastHash,
            m_starter.IsStarting() ? "another stream is still starting" : "server not running");
        return false;
    }

    // This same file, from this server, is what the TV plays right now —
    // so a subtitle change can switch in place, or at least resume there.
    const auto live = LivePosition(entry.fastHash);
    const bool inPlace = intent == StartIntent::SubtitleInPlace && live && device;

    StreamRequest request{
        .entry = entry,
        .tracks = tracks,
        .intent = intent,
        .startSeconds = startSeconds.value_or(StartPosition(entry, intent, live)),
        .playlist = device ? device->playlist : (IsLocalPlayerSelected() ? PlaylistType::HLS : PlaylistType::DASH),
        .deviceKey = device ? device->profileKey : LocalDeviceKey(),
        .inPlaceDevice = inPlace ? device : std::nullopt,
        .handsOver = IsLocalPlayerSelected() || device.has_value(),
        .forLocalPlayer = IsLocalPlayerSelected(),
        .device = IsLocalPlayerSelected() ? StreamDevice{.kind = DeviceKind::Local, .id = "", .name = m_localPlayer->name}
                  : device                ? StreamDeviceOf(*device)
                                          : StreamDevice{},
    };
    return m_starter.Start(std::move(request));
}

double SessionCore::StartPosition(const LibraryEntry& entry, StartIntent intent, std::optional<double> livePosition) const
{
    switch (intent)
    {
        case StartIntent::TrackChange: return 0.0;
        case StartIntent::SubtitleInPlace: return livePosition.value_or(entry.resumeStartSeconds);
        case StartIntent::FreshPlay: break;
    }
    return entry.resumeStartSeconds;
}

// The TV's position while it plays this server's stream of fastHash.
std::optional<double> SessionCore::LivePosition(const std::string& fastHash) const
{
    const auto& status = m_tracker.Status();
    if (!SelectedDevice() || !status || !status->isFromThisServer || !PlaybackTracker::IsControllable(*status) ||
        !IsPolledTarget(m_playing.target) || m_playing.fastHash != fastHash)
    {
        return std::nullopt;
    }
    return status->currentTimeSeconds;
}

void SessionCore::OnSwitchedInPlace(const StreamRequest& request, const StreamInitiation& result)
{
    NotePlaying(request, result, request.inPlaceDevice ? request.inPlaceDevice->kind : std::string());

    // So the new track shows without waiting for the next poll.
    m_tracker.QueryNow();
    PublishNowPlaying();
}

void SessionCore::OnStreamReady(const StreamRequest& request, const StreamInitiation& result)
{
    if (request.forLocalPlayer)
    {
        HandOverLocal(request, result);
        FinishPush(request.entry.fastHash, "");
        return;
    }

    const auto device = SelectedDevice();
    NotePlaying(request, result, device ? device->kind : "");
    if (device)
    {
        LoadOnTv(*device, request, result);
    }
    FinishPush(request.entry.fastHash, "");
    PublishNowPlaying();
}

void SessionCore::OnStreamFailed(const StreamRequest& request, const std::string& error)
{
    auto params = TitleParams(request.entry.fastHash);
    params["error"] = error.empty() ? ErrorCode::Unknown : error;
    ShowNotice(NoticeCode::StreamStartFailed, std::move(params), request.entry.fastHash);
    FinishPush(request.entry.fastHash, error.empty() ? ErrorCode::Unknown : error);
    PublishNowPlaying();
    HandleStreamStartFailure(request.entry.fastHash, error);
}

// The stream of request is what plays now: on target, with the tracks the
// engine says it plays. The card's pending picks are done: the engine's
// history has the tracks from now on.
void SessionCore::NotePlaying(const StreamRequest& request, const StreamInitiation& result, const std::string& target)
{
    const auto& fastHash = request.entry.fastHash;
    m_playing = Playing{fastHash, result.audioTrackId, result.subtitleTrackId, target};
    m_skips.Start(fastHash);
    m_autoplay.StreamStarted(fastHash);
    m_picks.Clear(fastHash);
    PublishLibrary();
    PublishAutoplay();
}

void SessionCore::HandOverLocal(const StreamRequest& request, const StreamInitiation& result)
{
    const auto kind = m_localPlayer ? m_localPlayer->kind : std::string(DeviceKind::Airplay);
    NotePlaying(request, result, kind);
    // A push opens the player full screen: the computer may be by a TV.
    const bool pushed = m_push && m_push->entryId == request.entry.fastHash;
    LocalPlayback local;
    local.url = result.serverUrl + "/stream/" + result.streamAddress;
    local.startSeconds = request.startSeconds;
    local.playbackId = m_local.playbackId + 1;
    local.positionSeconds = request.startSeconds;
    local.fullScreen = pushed;
    local.commandId = m_local.commandId;
    m_local = std::move(local);
    Log::Info(LogCategory::App, "{} player gets {} from {:.1f}", kind, m_local.url, request.startSeconds);
    PublishNowPlaying();
}

void SessionCore::LoadOnTv(const ReceiverDevice& device, const StreamRequest& request, const StreamInitiation& result)
{
    if (m_loading)
    {
        Log::Info(LogCategory::UI, "LOAD of {} ignored: another one is in flight", request.entry.fastHash);
        return;
    }
    m_loading = true;

    const ReceiverLoadRequest load{
        .contentUrl = result.serverUrl + "/stream/" + result.streamAddress,
        .playlist = request.playlist,
        .title = request.entry.title,
        .fastHash = request.entry.fastHash,
        .subtitleTracks = SubtitleTracks(request.entry, result),
        .activeSubtitleTrackIndex = result.subtitleTrackId,
        .startTimeSeconds = request.startSeconds,
    };

    m_directWatch.Disarm();
    m_directLoad.reset();
    if (result.path == "direct")
    {
        m_directLoad = DirectLoad{device, request, result};
    }

    // Up to ~6 s for a cold receiver launch.
    m_commandWorker.Run(
        [this, device, load]
        {
            const auto answer = m_backend->Load(device, load);
            Post([this, answer] { OnLoaded(answer); });
        });
}

void SessionCore::OnLoaded(CastCommandResult result)
{
    m_loading = false;
    if (result == CastCommandResult::Unreachable)
    {
        ShowNotice(NoticeCode::DeviceUnreachable, {{"device", SelectedDeviceName()}}, m_playing.fastHash);
    }
    if (m_directLoad && result != CastCommandResult::Unreachable)
    {
        m_directWatch.Arm(m_directLoad->request.entry.fastHash, m_directLoad->request.startSeconds,
            DirectFallbackWatch::Clock::now());
    }

    // So the new session shows without waiting for the next poll.
    m_tracker.QueryNow();
    PublishNowPlaying();
}

// ---- Direct playback's fallback to the relay --------------------------------

void SessionCore::CheckDirectPlayback(const PolledStatus& polled)
{
    if (!m_directLoad || !m_directWatch.IsArmed() || polled.device.receiverId != m_directLoad->device.receiverId)
    {
        return;
    }

    switch (m_directWatch.OnStatus(polled.status, DirectFallbackWatch::Clock::now()))
    {
        case DirectFallbackWatch::Verdict::Watching: return;
        case DirectFallbackWatch::Verdict::Playing:
            Log::Info(LogCategory::Remote, "{} plays straight from the peer", m_directLoad->request.entry.fastHash);
            m_directLoad.reset();
            return;
        case DirectFallbackWatch::Verdict::FallBack: FallBackToRelay(); return;
    }
}

// Once per playback: a relay that fails too shows its error as any LOAD.
// The peer's stream keeps running, so nothing is converted again.
void SessionCore::FallBackToRelay()
{
    const auto load = *std::exchange(m_directLoad, std::nullopt);
    const auto resumeSeconds = m_directWatch.ResumeSeconds();
    Log::Warning(LogCategory::Remote, "{}: {} didn't play it from the peer; reloading through the relay at {:.1f}",
        load.request.entry.fastHash, load.device.name, resumeSeconds);

    m_commandWorker.Run(
        [this, load, resumeSeconds]
        {
            const auto serverUrl = m_backend->FallBackToRelay(load.request.entry.fastHash, load.request.deviceKey);
            Post([this, load, resumeSeconds, serverUrl] { OnRelayUrl(load, resumeSeconds, serverUrl); });
        });
}

void SessionCore::OnRelayUrl(
    const DirectLoad& load, double resumeSeconds, const std::optional<std::string>& serverUrl)
{
    const auto selected = SelectedDevice();
    if (!serverUrl || m_playing.fastHash != load.request.entry.fastHash || !selected ||
        selected->receiverId != load.device.receiverId)
    {
        Log::Info(LogCategory::Remote, "no relay reload of {}: {}", load.request.entry.fastHash,
            serverUrl ? "playback moved on" : "no relay");
        return;
    }

    auto request = load.request;
    request.startSeconds = resumeSeconds;
    auto result = load.result;
    result.serverUrl = *serverUrl;
    result.path = "relay";
    LoadOnTv(*selected, request, result);
}

// Every subtitle track the file has, so a later switch can happen in place —
// the engine declares only the ones it can serve (see
// Engine::LoadCastDevice).
std::vector<CastSubtitleTrackRef> SessionCore::SubtitleTracks(
    const LibraryEntry& entry, const StreamInitiation& result)
{
    std::vector<CastSubtitleTrackRef> tracks;
    for (const auto& track : entry.subtitleTracks)
    {
        tracks.push_back({track.index, std::format("{}/stream/{}/{}.vtt", result.serverUrl, result.streamId, track.index)});
    }
    return tracks;
}

// ---- Device commands -------------------------------------------------------

void SessionCore::PlayPause()
{
    const auto device = SelectedDevice();
    const auto& status = m_tracker.Status();
    if (!device || !status || m_commandInFlight)
    {
        Log::Info(LogCategory::UI, "Play/Pause ignored: {}", status ? CommandBlocker() : "no TV status yet");
        return;
    }

    const bool shouldPause = status->state == CastPlaybackState::Playing;
    Log::Info(LogCategory::UI, "{} on {} (TV state {})", shouldPause ? "Pause" : "Play", device->name, status->state);
    RunCommand(*device,
        [this, shouldPause](const ReceiverDevice& target)
        { return shouldPause ? m_backend->Pause(target) : m_backend->Play(target); });
}

void SessionCore::Stop()
{
    const auto device = SelectedDevice();
    if (!device || m_commandInFlight)
    {
        Log::Info(LogCategory::UI, "Stop ignored: {}", CommandBlocker());
        return;
    }

    const auto& status = m_tracker.Status();
    Log::Info(LogCategory::UI, "Stop on {} at {:.1f} ({})", device->name, status ? status->currentTimeSeconds : 0.0,
        m_playing.fastHash.empty() ? "nothing playing" : m_playing.fastHash);

    m_directWatch.Disarm();
    m_directLoad.reset();

    // Before the command, so the IDLE it causes is never taken as the end
    // of the video (and never starts the next one).
    if (!m_playing.fastHash.empty())
    {
        m_backend->NotifyStoppedByUser(m_playing.fastHash);
    }
    CancelCountdown();

    RunCommand(*device, [this](const ReceiverDevice& target) { return m_backend->Stop(target); });
}

void SessionCore::Seek(double positionSeconds)
{
    const auto device = SelectedDevice();
    if (!device)
    {
        Log::Info(LogCategory::UI, "Seek to {:.1f} ignored: {}", positionSeconds, CommandBlocker());
        return;
    }

    // Dragging the slider must not drop the final position: the latest
    // seek goes out once the command in flight is done.
    if (m_commandInFlight)
    {
        Log::Info(LogCategory::UI, "Seek to {:.1f} queued: a cast command is in flight", positionSeconds);
        m_pendingSeek = positionSeconds;
        return;
    }
    RunSeek(*device, positionSeconds);
}

void SessionCore::RunSeek(const ReceiverDevice& device, double positionSeconds)
{
    const auto& status = m_tracker.Status();
    const auto* entry = FindEntry(m_playing.fastHash);
    Log::Info(LogCategory::UI, "Seek {:.1f} → {:.1f} (TV duration {:.1f}, library duration {:.1f})",
        status ? status->currentTimeSeconds : 0.0, positionSeconds, status ? status->durationSeconds : 0.0,
        entry ? entry->durationSeconds : 0.0);

    const auto playing = m_playing;
    RunCommand(device,
        [this, positionSeconds, playing](const ReceiverDevice& target)
        {
            const auto result = m_backend->Seek(target, positionSeconds);

            // A seek to the very end can go IDLE/FINISHED before a poll
            // ever reports a position near it, and the end would then be
            // judged from the spot before the seek. A receiver still playing
            // overwrites this with where it really landed.
            if (result == CastCommandResult::Success && !playing.fastHash.empty())
            {
                m_backend->ReportPlaybackProgress(
                    playing.fastHash, positionSeconds, playing.audioTrackId, playing.subtitleTrackId);
            }
            return result;
        });
}

void SessionCore::CheckSkip(double positionSeconds)
{
    if (!m_settings.skipIntrosAndCredits || m_commandInFlight || m_starter.IsStarting() || m_loading)
    {
        return;
    }
    const auto* entry = FindEntry(m_playing.fastHash);
    const auto converted = entry ? PlayingConversion(*entry) : std::nullopt;
    const auto target = converted ? m_skips.Target(*entry, positionSeconds, *converted) : std::nullopt;
    if (!target)
    {
        return;
    }

    Log::Info(LogCategory::Skip, "{}: skipping {:.1f} → {:.1f} on {}", entry->title, positionSeconds, *target,
        m_playing.target);
    if (IsLocalTarget(m_playing.target))
    {
        SendLocalCommand("seek", *target);
    }
    else if (const auto device = SelectedDevice())
    {
        RunSeek(*device, *target);
    }
}

// How far the playing video's own conversion has got; std::nullopt when
// what converts is something else, or nothing.
std::optional<SkipPlayback::Converted> SessionCore::PlayingConversion(const LibraryEntry& entry) const
{
    if (m_transcode.fastHash != entry.fastHash || m_transcode.percent < 0.0)
    {
        return std::nullopt;
    }
    return SkipPlayback::Converted{
        .seconds = m_transcode.percent / 100.0 * entry.durationSeconds, .completed = m_transcode.percent >= 100.0};
}

void SessionCore::RunCommand(const ReceiverDevice& device, std::function<CastCommandResult(const ReceiverDevice&)> send)
{
    m_commandInFlight = true;
    PublishNowPlaying();

    m_commandWorker.Run(
        [this, device, send = std::move(send)]
        {
            const auto result = send(device);
            Post([this, device, result] { OnCommandDone(device, result); });
        });
}

void SessionCore::OnCommandDone(const ReceiverDevice& device, CastCommandResult result)
{
    m_commandInFlight = false;
    if (result == CastCommandResult::Unreachable)
    {
        ShowNotice(NoticeCode::DeviceUnreachable, {{"device", SelectedDeviceName()}}, m_playing.fastHash);
    }

    const auto selected = SelectedDevice();
    if (m_pendingSeek && selected && selected->receiverId == device.receiverId)
    {
        const auto position = *m_pendingSeek;
        m_pendingSeek.reset();
        RunSeek(*selected, position);
        return;
    }
    m_pendingSeek.reset();

    // So the UI shows the command's effect without waiting for the next poll.
    m_tracker.QueryNow();
    PublishNowPlaying();
}

std::string SessionCore::CommandBlocker() const
{
    if (!SelectedDevice())
    {
        return "no device selected";
    }
    return m_commandInFlight ? "a cast command is in flight" : "";
}

// ---- The TV's status and the end of playback -------------------------------

PollContext SessionCore::MakePollContext() const
{
    PollContext context;
    context.token = m_autoplay.Token();

    if (IsPolledTarget(m_playing.target) && !m_playing.fastHash.empty())
    {
        context.progress = TrackChoice{m_playing.fastHash, m_playing.audioTrackId, m_playing.subtitleTrackId};

        // While a stream is starting or loading, the receiver still reports
        // the previous session: nothing to judge an end by. A direct load's
        // error isn't an end either: it's reloaded through the relay.
        if (!m_starter.IsStarting() && !m_loading && !m_directWatch.IsArmed())
        {
            context.judgedFastHash = m_playing.fastHash;
        }
    }
    return context;
}

void SessionCore::OnPolledStatus(const PolledStatus& polled)
{
    CheckDirectPlayback(polled);
    RestoreFromTv(polled.status);
    const auto& status = polled.status;
    if (status.isFromThisServer && status.state == CastPlaybackState::Playing && IsPolledTarget(m_playing.target) &&
        status.fastHash == m_playing.fastHash)
    {
        CheckSkip(status.currentTimeSeconds);
    }
    if (!polled.context.judgedFastHash.empty())
    {
        OnEndVerdict(polled.endKind, polled.context.judgedFastHash, polled.context.token);
    }
    PublishNowPlaying();
}

// After a relaunch the TV may still be playing (or paused on) a file this
// server streamed: take it back as what plays, and its folder as the
// playlist, so progress is reported again and its end can start the next
// one. The real tracks aren't known; the entry's defaults (its history)
// are assumed.
void SessionCore::RestoreFromTv(const CastPlaybackStatus& status)
{
    if (!m_playing.fastHash.empty() || m_starter.IsStarting() || m_loading || !status.isFromThisServer ||
        !PlaybackTracker::IsControllable(status))
    {
        return;
    }
    const auto* entry = FindEntry(status.fastHash);
    if (entry == nullptr)
    {
        return;
    }

    const auto device = SelectedDevice();
    if (!device)
    {
        return;
    }

    const TrackChoice tracks{entry->fastHash, entry->defaultAudioTrackId, entry->defaultSubtitleTrackId};
    m_playing = Playing{entry->fastHash, tracks.audioTrackId, tracks.subtitleTrackId, device->kind};
    m_skips.Start(entry->fastHash);

    const auto section = std::ranges::find_if(m_library.sections, [&](const LibrarySection& candidate)
        { return candidate.kind == "folder" && std::ranges::contains(candidate.fastHashes, entry->fastHash); });
    Log::Info(LogCategory::App, "restored now playing from the TV: {} ({}) {} at {:.1f}, tracks assumed audio={} subtitle={}",
        entry->title, entry->fastHash, status.state, status.currentTimeSeconds, tracks.audioTrackId,
        DescribeSubtitle(tracks.subtitleTrackId));
    RequestPlaylist(entry->fastHash, section == m_library.sections.end() ? "" : section->sectionId, false);
}

// The first Finished or Stopped after the video was seen playing ends it;
// only Finished leads to the next video.
void SessionCore::ShowEndNotice(PlaybackEndKind endKind, const std::string& fastHash)
{
    auto params = TitleParams(fastHash);
    if (endKind == PlaybackEndKind::Finished)
    {
        ShowNotice(NoticeCode::PlaybackFinished, std::move(params), fastHash);
        return;
    }
    if (const auto device = SelectedDeviceName(); !device.empty() && IsPolledTarget(m_playing.target))
    {
        params["device"] = device;
    }
    ShowNotice(NoticeCode::PlaybackStopped, std::move(params), fastHash);
}

void SessionCore::OnEndVerdict(PlaybackEndKind endKind, const std::string& fastHash, int token)
{
    if (endKind == PlaybackEndKind::Playing)
    {
        m_autoplay.NotePlaying(fastHash, token);
        return;
    }
    if (!PlaybackEndKinds::IsEnd(endKind))
    {
        return;
    }

    // Every poll after an end answers the same, hence Debug.
    if (!m_autoplay.AwaitsEnd(fastHash, token))
    {
        Log::Debug(LogCategory::Playlist, "{} {} ignored: {}", endKind, fastHash, m_autoplay.DescribeEndState(fastHash, token));
        return;
    }
    m_autoplay.MarkEndHandled();
    Log::Info(LogCategory::Playlist, "{} {}: end handled", endKind, fastHash);
    ShowEndNotice(endKind, fastHash);

    if (endKind == PlaybackEndKind::Finished)
    {
        ScheduleNext(fastHash);
    }
}

void SessionCore::ReportLocalPlayback(double positionSeconds, bool ended)
{
    if (!IsLocalTarget(m_playing.target) || m_playing.fastHash.empty())
    {
        return;
    }

    const auto playing = m_playing;
    const int token = m_autoplay.Token();
    m_local.positionSeconds = positionSeconds;

    if (!ended)
    {
        m_autoplay.NotePlaying(playing.fastHash, token);
        m_statusWorker.Run(
            [this, playing, positionSeconds]
            {
                m_backend->ReportPlaybackProgress(
                    playing.fastHash, positionSeconds, playing.audioTrackId, playing.subtitleTrackId);
            });
        CheckSkip(positionSeconds);
        PublishNowPlaying();
        return;
    }

    Log::Info(LogCategory::UI, "{}: played to end at {:.1f}", m_playing.target, positionSeconds);
    m_local.ended = true;
    // AVPlayer also "ends" at the end of a conversion that died halfway:
    // the engine judges by the position.
    m_statusWorker.Run(
        [this, playing, positionSeconds, token]
        {
            const auto endKind = m_backend->ClassifyLocalEnd(playing.fastHash, positionSeconds, "Ended");
            Post([this, endKind, fastHash = playing.fastHash, token] { OnEndVerdict(endKind, fastHash, token); });
        });
}

void SessionCore::LocalPlayerClosed()
{
    Log::Info(LogCategory::UI, "{} player closed ({})", m_playing.target.empty() ? "local" : m_playing.target,
        m_playing.fastHash.empty() ? "none" : m_playing.fastHash);
    m_local.url.clear();
    CancelCountdown();
    PublishNowPlaying();
}

// ---- Autoplay --------------------------------------------------------------

void SessionCore::RequestPlaylist(const std::string& fastHash, const std::string& sectionId, bool isAutoplay)
{
    m_thread.Cancel(m_countdownTimer);
    m_countdownTimer = 0;
    m_autoplay.Request(fastHash, sectionId, isAutoplay);
    PublishAutoplay();
}

// With autoplay on, counts down to the next video; with it off nothing
// happens — Next still works.
void SessionCore::ScheduleNext(const std::string& fastHash)
{
    if (!m_settings.autoplayNextInFolder)
    {
        Log::Info(LogCategory::Playlist, "no next video after {}: autoplay off", fastHash);
        return;
    }

    const auto next = NextFastHash(fastHash);
    const auto* entry = next ? FindEntry(*next) : nullptr;
    if (entry == nullptr)
    {
        Log::Info(LogCategory::Playlist, "no next video after {}: {}", fastHash, NoNextReason());
        return;
    }

    m_autoplay.StartCountdown(
        AutoplayCountdown{entry->fastHash, entry->title, std::chrono::system_clock::now() + m_timings.autoplayCountdown});
    m_countdownTimer = m_thread.PostAfter(
        m_timings.autoplayCountdown, [this, nextFastHash = entry->fastHash] { OnCountdownFired(nextFastHash); });
    PublishAutoplay();
}

void SessionCore::OnCountdownFired(const std::string& nextFastHash)
{
    m_countdownTimer = 0;
    const auto& countdown = m_autoplay.Countdown();
    if (!countdown || countdown->nextFastHash != nextFastHash)
    {
        return;
    }

    m_autoplay.CancelCountdown();
    Log::Info(LogCategory::Playlist, "countdown fired → {}", nextFastHash);
    Autoplay(nextFastHash);
    PublishAutoplay();
}

void SessionCore::CancelAutoplay()
{
    Log::Info(LogCategory::UI, "countdown Cancel");
    CancelCountdown();
}

// Cancel: the chain stops here. Nothing else changes, so Next still works.
void SessionCore::CancelCountdown()
{
    m_thread.Cancel(m_countdownTimer);
    m_countdownTimer = 0;

    if (const auto cancelled = m_autoplay.CancelCountdown())
    {
        const auto left = std::chrono::duration<double>(cancelled->deadline - std::chrono::system_clock::now());
        Log::Info(LogCategory::Playlist, "countdown → {} cancelled, {:.1f}s left", cancelled->nextFastHash,
            std::max(0.0, left.count()));
    }
    PublishAutoplay();
}

// Next, or Now on the countdown.
void SessionCore::PlayNextNow()
{
    const auto& countdown = m_autoplay.Countdown();
    const auto& current = m_autoplay.CurrentFastHash();
    const auto next = countdown ? std::optional(countdown->nextFastHash) : NextFastHash(current);

    Log::Info(LogCategory::UI, "Next: {} → {}", current.empty() ? "none" : current,
        next ? *next : "no next (" + NoNextReason() + ")");
    CancelCountdown();
    if (next)
    {
        Autoplay(*next);
    }
}

// Starts fastHash like its card's Play: its pending picks (usually none —
// the engine's folder memory carries the season's choices) and the resume
// point, looked up now, since it may have changed while the previous video
// played.
void SessionCore::Autoplay(const std::string& fastHash)
{
    const auto* entry = FindEntry(fastHash);
    if (entry == nullptr)
    {
        Log::Warning(LogCategory::Playlist, "autoplay {}: no longer in the library", fastHash);
        return;
    }

    const auto sectionId = m_autoplay.SectionId();
    if (StartStream(LibraryEntry(*entry), ChosenTracks(fastHash), StartIntent::FreshPlay))
    {
        RequestPlaylist(fastHash, sectionId, true);
    }
}

// A video autoplay picked couldn't start: one that's gone from disk (an
// unplugged drive since the last scan) is skipped; any other error ends the
// chain.
void SessionCore::HandleStreamStartFailure(const std::string& fastHash, const std::string& error)
{
    if (!m_autoplay.IsAutoStarted(fastHash) || error != ConversionErrors::ToString(ConversionError::FileUnreadable) || !m_autoplay.NoteUnreadable())
    {
        return;
    }
    if (const auto next = NextFastHash(fastHash))
    {
        Autoplay(*next);
    }
}

}  // namespace mango
