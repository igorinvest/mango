#include "Engine.hpp"

#include <format>
#include <thread>

#include <glaze/glaze.hpp>

#include "CurrentConversion.hpp"
#include "EngineRemote.hpp"
#include "EnginePushPlayer.hpp"
#include "EngineRemoteHost.hpp"
#include "EngineStreams.hpp"
#include "ShutdownCoordinator.hpp"
#include "chromecast/CastStatusLog.hpp"
#include "chromecast/ChromecastControl.hpp"
#include "chromecast/ChromecastDiscovery.hpp"
#include "chromecast/ChromecastStatus.hpp"
#include "configuration/AutoplaySetting.hpp"
#include "configuration/EncodingPreset.hpp"
#include "configuration/ListenModeSetting.hpp"
#include "configuration/OneStreamSetting.hpp"
#include "configuration/DlnaServerSetting.hpp"
#include "dlna/server/DlnaMediaServer.hpp"
#include "configuration/Languages.hpp"
#include "configuration/Settings.hpp"
#include "configuration/StreamStartDelay.hpp"
#include "configuration/TrackPreferencesStore.hpp"
#include "configuration/VideoTranscodeMode.hpp"
#include "file/File.hpp"
#include "log/Log.hpp"
#include "media/MediaBackend.hpp"
#include "pipeline/playback/FolderTrackMemory.hpp"
#include "pipeline/library/Library.hpp"
#include "pipeline/playback/PlaybackEndDetector.hpp"
#include "pipeline/playback/PlaybackHistory.hpp"
#include "pipeline/StreamId.hpp"
#include "pipeline/stream/StreamManager.hpp"
#include "pipeline/StreamPipeline.hpp"
#include "pipeline/playback/TrackSelector.hpp"
#include "server/StreamingSession.hpp"
#include "server/StreamActivity.hpp"
#include "session/EngineSessionBackend.hpp"
#include "remote/RemoteCore.hpp"
#include "remote/forwarding/RemoteLinkHandler.hpp"
#include "remote/RemoteStreaming.hpp"
#include "session/Session.hpp"
#include "pipeline/stream/profiles/DeviceProfiles.hpp"
#include "pipeline/stream/subtitles/SubtitleExtractor.hpp"
#include "pipeline/stream/profiles/SupportedFormats.hpp"

namespace mango
{

namespace
{

// What Play would start entry with when nothing is picked (see
// TrackSelector) — so a card shows it. -1 when the list is empty, and for
// subtitles also when they'd be off.
void ApplyDefaultTracks(
    LibraryEntry& entry, const FileRecord& file, const PlaybackRecord* played, const TrackPreferences& preferences)
{
    const TrackContext context{.preferences = preferences,
        .played = played ? std::optional(*played) : std::nullopt,
        .folder = FolderTrackMemory::GetInstance().Get(file.filePath)};
    const auto selection = TrackSelector::SelectTracks(file, {}, context);

    entry.defaultAudioTrackId = selection.audioTrackId.value_or(-1);

    // A track left out of the list (an external file that failed to
    // convert) can't be shown pre-selected.
    const auto subtitle = selection.subtitleTrackId.value_or(-1);
    entry.defaultSubtitleTrackId =
        std::ranges::contains(entry.subtitleTracks, subtitle, &TrackInfo::index) ? subtitle : -1;
}

const char* PlaylistName(PlaylistType playlist) { return PlaylistTypes::Name(playlist).data(); }

std::string ToString(ChromecastPlaybackState state)
{
    switch (state)
    {
        case ChromecastPlaybackState::Idle: return "Idle";
        case ChromecastPlaybackState::Active: return "Active";
        case ChromecastPlaybackState::Buffering: return "Buffering";
        case ChromecastPlaybackState::Playing: return "Playing";
        case ChromecastPlaybackState::Paused: return "Paused";
        case ChromecastPlaybackState::Unreachable: break;
    }

    return "Unreachable";
}

// The receiver keeps the duration it read from the manifest at LOAD — while
// converting, that's only what was muxed so far (or nothing, for a dynamic
// manifest), and it isn't updated once the manifest turns final. Once this
// server's conversion of the casted file has finished, the library's own
// duration is the real one, and the whole file can be seeked into.
std::optional<double> FinishedConversionDuration(const ChromecastPlaybackStatus& status)
{
    if (!status.isFromThisServer)
    {
        return std::nullopt;
    }

    const auto streamId = StreamId::FromStreamUrl(status.contentUrl);
    const auto record = streamId ? StreamManager::GetInstance().FindStream(*streamId) : std::nullopt;
    if (!record || !record->completed || record->failed || record->record.mediaInfo.durationSec <= 0)
    {
        return std::nullopt;
    }

    return static_cast<double>(record->record.mediaInfo.durationSec);
}

// The app's stream behind a ".../stream/<streamId>/<file>" content URL this
// server handed out, while it's still running.
std::optional<StreamInfo> AppStreamOf(const ChromecastPlaybackStatus& status)
{
    const auto streamId = status.isFromThisServer ? StreamId::FromStreamUrl(status.contentUrl) : std::nullopt;
    const auto stream = streamId ? StreamManager::GetInstance().FindStream(*streamId) : std::nullopt;
    return stream && stream->owner == StreamOwner::App() ? stream : std::nullopt;
}

// Whether the TV plays a stream of this server that isn't the app's: a
// paired Mango casting this library to the same TV. Someone else's
// playback, like another server's.
bool PlaysAnotherOwnersStream(const ChromecastPlaybackStatus& status)
{
    const auto streamId = status.isFromThisServer ? StreamId::FromStreamUrl(status.contentUrl) : std::nullopt;
    const auto stream = streamId ? StreamManager::GetInstance().FindStream(*streamId) : std::nullopt;
    return stream && stream->owner != StreamOwner::App();
}

// The fastHash of the file behind the app's stream on the TV; empty for
// anything else.
std::string StreamFastHash(const ChromecastPlaybackStatus& status)
{
    const auto stream = AppStreamOf(status);
    return stream ? stream->record.fastHash : std::string();
}

std::string ToString(ChromecastCommandResult result)
{
    switch (result)
    {
        case ChromecastCommandResult::Success: return "Success";
        case ChromecastCommandResult::SentUnconfirmed: return "SentUnconfirmed";
        case ChromecastCommandResult::NoActiveMedia: return "NoActiveMedia";
        case ChromecastCommandResult::Unreachable: break;
    }

    return "Unreachable";
}

std::string DeviceName(const std::string& ipAddress, int port) { return std::format("{}:{}", ipAddress, port); }

// Sends nothing itself: logs the command's result, then returns it.
std::string LogCastCommand(
    const std::string& ipAddress, int port, const std::string& command, ChromecastCommandResult result)
{
    auto text = ToString(result);
    CastStatusLog::GetInstance().OnCommand(DeviceName(ipAddress, port), command, text);
    return text;
}

std::string DescribeSubtitleTrack(int index) { return index >= 0 ? std::to_string(index) : "off"; }

// A request's track for the log: "auto" when the engine picks.
std::string DescribeRequested(std::optional<int> index, bool subtitle)
{
    if (!index) return "auto";
    return subtitle ? DescribeSubtitleTrack(*index) : std::to_string(*index);
}

}  // namespace

namespace
{

// kind as the apps get it, after telling session when it ends the app's
// stream.
std::string NoteIfEnded(StreamingSession& session, const std::string& fastHash, PlaybackEndKind kind)
{
    // Only the app's stream's end ends its session: an older file's late
    // verdict says nothing about what plays now.
    const auto current = StreamManager::GetInstance().GetStream(StreamOwner::App());
    const bool ended = kind == PlaybackEndKind::Finished || kind == PlaybackEndKind::Stopped;
    if (ended && current && current->record.fastHash == fastHash)
    {
        session.NotePlaybackEnded(StreamOwner::App());
    }
    return PlaybackEndDetector::ToString(kind);
}

// A TV still playing or paused on this server's stream keeps its session
// open.
void NoteSessionActivity(StreamingSession& session, const CastPlaybackStatus& status)
{
    // fastHash is only set for this server's current stream.
    const bool active = status.state == "Playing" || status.state == "Paused" || status.state == "Buffering";
    if (active && !status.fastHash.empty())
    {
        session.NoteStillPlaying(StreamOwner::App());
    }
}

// A video evicted from the library takes its playback history with it.
void ConnectLibraryToHistory()
{
    // PlaybackHistory before Library: on first launch after an update it
    // imports the playback history library.json used to hold, which
    // Library's first save would otherwise drop.
    auto& history = PlaybackHistory::GetInstance();

    Library::GetInstance().SetFilesRemovedListener(
        [&history](const std::vector<std::string>& fastHashes)
        {
            for (const auto& fastHash : fastHashes)
            {
                history.Remove(fastHash);
            }
        });
}

// The session's library state, as the apps get it.
LibraryState ReadLibrary(const Session* session)
{
    LibraryState state;
    if (session)
    {
        constexpr glz::opts lenient{.error_on_unknown_keys = false};
        if (glz::read<lenient>(state, session->GetPartJson(SessionPart::Library)))
        {
            return {};
        }
    }
    return state;
}

}  // namespace

struct Engine::Impl
{
    StreamingSession session;
    bool started = false;

    // Browse mode, while "dlnaServerEnabled" is on. After session: stopped
    // before it goes.
    DlnaMediaServer dlnaServer{[this]
        {
            const auto status = session.GetStatus();
            return status.isListening && !status.ip.empty() ? std::format("http://{}:{}", status.ip, status.port)
                                                           : std::string();
        },
        [this] { return ReadLibrary(appSession.get()); }};

    // Created by the Engine constructor: it calls back into the engine.
    std::unique_ptr<Session> appSession;

    RemoteStreaming remote;

    // What paired Mangos push plays through appSession; detached first.
    std::shared_ptr<EnginePushPlayer> pushPlayer;

    // Engine calls for entries of a paired peer's library.
    EngineRemote remoteCalls{session, remote};
    CurrentConversion conversion{
        [this](const std::string& entryId) { return remoteCalls.TranscodeStatusOf(entryId); }};
};

namespace
{

// A video a TV browsing Mango asked for: the default tracks, the DLNA
// profile, as the TV's own stream (see StreamOwner), next to the app's. Its
// stream ID, or nullopt.
std::optional<std::string> StartDlnaStream(StreamingSession& session, const std::string& fastHash, const std::string& clientIp)
{
    Log::Info(LogCategory::Stream, "DLNA TV {} plays {}", clientIp, fastHash);
    const auto owner = StreamOwner::Dlna(clientIp);
    const auto serverUrl = session.Open(owner);
    if (!serverUrl)
    {
        return std::nullopt;
    }

    StreamInitiation started;
    started.serverUrl = *serverUrl;
    const StreamDevice device{.kind = "dlnaBrowse", .id = clientIp, .name = ""};
    EngineStreams::Start(
        started, owner, fastHash, {}, StreamTargets::Resolve(PlaylistType::Progressive, {}), device);
    if (!started.success)
    {
        Log::Error(LogCategory::Stream, "no DLNA stream started for {}: {}", fastHash, started.error);
        session.NotePlaybackEnded(owner);
        return std::nullopt;
    }
    return started.streamId;
}

// The port stays open while the media server runs: TVs browse it any time.
void ApplyDlnaServer(StreamingSession& session, DlnaMediaServer& server, bool on)
{
    if (on)
    {
        session.SetHeldOpen(true);
        server.Start();
        return;
    }
    server.Stop();
    session.SetHeldOpen(false);
}

}  // namespace

std::unique_ptr<Engine::Impl> Engine::MakeImpl(const EngineOptions& options)
{
    // Before anything reads the data folder: Impl's members load their files.
    if (!options.dataFolder.empty())
    {
        File::SetApplicationDataPath(File::FromUtf8(options.dataFolder));
    }

    // Only what's given: the register is shared by every engine of the
    // process.
    auto& callbacks = CallbackRegister::GetInstance();
    if (options.openFile)
    {
        callbacks.SetOpenFileHandler(options.openFile);
    }
    if (options.openFolder)
    {
        callbacks.SetOpenFolderHandler(options.openFolder);
    }
    if (options.secretStore.IsSet())
    {
        callbacks.SetSecretStoreHandlers(options.secretStore);
    }

    return std::make_unique<Impl>();
}

Engine::Engine(EngineOptions options) : impl(MakeImpl(options))
{
    if (!options.appVersion.empty())
    {
        ApplyAppVersion(options.appVersion);
    }
    ::Log::OpenAppLog(File::getApplicationDataPath() / "logs");

    ConnectLibraryToHistory();

    impl->appSession = std::make_unique<Session>(std::make_unique<EngineSessionBackend>(*this));

    // The TV fetches a remote stream from this server's /remote/... route.
    const remote::RemoteLinkHandler handler(
        [&remote = impl->remote](const std::string& peerId) { return remote.Core().FindClient(peerId); });
    impl->session.SetRemoteHandler(
        [handler](const httplib::Request& req, httplib::Response& res) { handler.Handle(req, res); });
    impl->session.SetDlnaHandler([&server = impl->dlnaServer](const httplib::Request& req, httplib::Response& res)
        { server.Handle(req, res); });
    impl->dlnaServer.SetStreamStarter([this](const std::string& fastHash, const std::string& clientIp)
        { return StartDlnaStream(impl->session, fastHash, clientIp); });
}

Engine::~Engine()
{
    // Its workers call into the engine: before anything else goes.
    if (impl->pushPlayer)
    {
        impl->pushPlayer->Detach();
    }
    impl->appSession.reset();
    Shutdown();
    MediaBackends::Get().StopProbe();
    PlaybackHistory::GetInstance().Flush();
}

void Engine::Shutdown()
{
    // Paired Mangos stop pushing to this one before its links go.
    if (impl->pushPlayer)
    {
        impl->pushPlayer->Detach();
    }
    impl->remote.Shutdown();
    Stop();
}

void Engine::Start()
{
    ShutdownCoordinator::InstallSignalHandler();

    if (impl->started)
    {
        return;
    }
    impl->started = true;

    Log::Info(LogCategory::Engine, "starting");

    // Finds ffmpeg and tests the encoders while the user picks a file.
    MediaBackends::Get().StartProbe();

    // Fire-and-forget: a one-shot network probe, not part of the server's
    // own lifecycle, so it isn't tracked/joined alongside serverThread.
    std::thread(
        []()
        {
            const auto discovery = ChromecastDiscovery::DiscoverAndPrint();
            ChromecastStatus::CheckAllAndPrint(discovery.devices);
        })
        .detach();

    impl->session.Enable(ListenModeSetting::GetListenOnlyWhileStreaming());
    ApplyDlnaServer(impl->session, impl->dlnaServer, DlnaServerSetting::Get());
    impl->appSession->Start();
    impl->remote.Core().SetHost(std::make_shared<EngineRemoteHost>(*this, impl->session));
    impl->pushPlayer = std::make_shared<EnginePushPlayer>(*impl->appSession);
    impl->remote.Core().SetPushPlayer(impl->pushPlayer);
    impl->remote.Start();
}

void Engine::Stop()
{
    if (!impl->started)
    {
        return;
    }
    impl->started = false;

    Log::Info(LogCategory::Engine, "stopping the server");
    ApplyDlnaServer(impl->session, impl->dlnaServer, false);
    impl->session.Disable();
}

ServerStatus Engine::GetStatus() const { return impl->session.GetStatus(); }


std::vector<std::string> Engine::GetSecurityBookmarks() const
{
    std::vector<std::string> bookmarks;

    for (const auto& file : Library::GetInstance().GetAllCachedFiles())
    {
        if (file.securityBookmark)
        {
            bookmarks.push_back(*file.securityBookmark);
        }
    }

    // Covers every file a scan found under the folder — those have no
    // bookmark of their own.
    for (const auto& folder : Library::GetInstance().GetFolders())
    {
        if (folder.securityBookmark)
        {
            bookmarks.push_back(*folder.securityBookmark);
        }
    }

    return bookmarks;
}

void Engine::PruneMissingLibraryFiles()
{
    Library::GetInstance().RemoveMissingFiles();
    Library::GetInstance().RescanFolders();
}

void Engine::SelectFile() { Library::GetInstance().SelectFile(); }

void Engine::SelectFolder() { Library::GetInstance().SelectFolder(); }

bool Engine::AddFile(const std::string& filePath)
{
    return Library::GetInstance().AddFile(File::FromUtf8(filePath), "");
}

void Engine::AddFolder(const std::string& folderPath)
{
    Library::GetInstance().AddFolder(File::FromUtf8(folderPath), "");
}

void Engine::RescanLibraryFolders() { Library::GetInstance().RescanFolders(); }

std::string Engine::GetLibraryEntriesJson() const
{
    std::vector<LibraryEntry> entries;
    const auto history = PlaybackHistory::GetInstance().GetAll();
    const auto preferences = TrackPreferencesStore::Get();

    for (const auto& file : Library::GetInstance().GetAllCachedFiles())
    {
        LibraryEntry entry;
        entry.fastHash = file.fastHash;
        entry.title = file.libraryName;
        entry.filePath = File::ToUtf8(file.filePath);

        if (const auto video = file.find_video_by_index())
        {
            entry.videoWidth = video->width;
            entry.videoHeight = video->height;
            entry.videoCodec = video->codec;
        }

        for (const auto& audio : file.mediaInfo.audios)
        {
            entry.audioTracks.push_back(TrackInfo{audio.index, audio.language, audio.title, false, {}});
        }

        // External files after the built-in tracks, as for subtitles.
        for (const auto& external : file.externalAudios)
        {
            entry.audioTracks.push_back(
                TrackInfo{external.index, external.language, "", true, external.title});
        }

        // Bitmap tracks (PGS, DVD) are left out: they can't be converted
        // to WebVTT, so no receiver could show them, and picking one used
        // to break playback (see LoadCastDevice).
        for (const auto& subtitle : file.mediaInfo.subtitles)
        {
            if (SubtitleExtractor::IsTextCodec(subtitle.codec))
            {
                entry.subtitleTracks.push_back(
                    TrackInfo{subtitle.index, subtitle.language, subtitle.title, false, {}});
            }
        }

        // External files after the built-in tracks. One that failed to
        // convert is left out, like a bitmap track.
        for (const auto& external : file.externalSubtitles)
        {
            if (SubtitleExtractor::CanExtract(file, external.index))
            {
                entry.subtitleTracks.push_back(
                    TrackInfo{external.index, external.language, "", true, external.title});
            }
        }

        const auto historyIt = history.find(file.fastHash);
        const PlaybackRecord* played = historyIt != history.end() ? &historyIt->second : nullptr;
        ApplyDefaultTracks(entry, file, played, preferences);

        if (played)
        {
            entry.lastPositionSeconds = played->positionSeconds;
            entry.resumeStartSeconds = played->ResumeStartSeconds();
            entry.isFullyWatched = played->completed;
            entry.lastPlayedAtUnixSeconds = played->updatedAtUnixSeconds;
        }

        entry.durationSeconds = static_cast<double>(file.mediaInfo.durationSec);
        entry.addedThisSession = file.addedThisSession;
        entry.addedAtUnixSeconds = file.addedAtUnixSeconds;
        entry.addedManually = file.addedManually;

        for (const auto& location : file.folderLocations)
        {
            const auto slash = location.relativePath.rfind('/');
            entry.folderLocations.push_back(LibraryEntryLocation{location.folderId,
                location.relativePath,
                slash == std::string::npos ? "" : location.relativePath.substr(0, slash)});
        }

        if (file.coverFileName)
        {
            entry.coverPath = File::ToUtf8(file.getMetadataFolder() / *file.coverFileName);
        }

        entries.push_back(std::move(entry));
    }

    const auto json = glz::write_json(entries);
    return json ? *json : "[]";
}

std::string Engine::GetLibraryFoldersJson() const
{
    std::vector<LibraryFolderEntry> entries;

    for (const auto& folder : Library::GetInstance().GetFolders())
    {
        auto name = File::ToUtf8(folder.rootPath.filename());
        if (name.empty())
        {
            name = File::ToUtf8(folder.rootPath);
        }

        entries.push_back(LibraryFolderEntry{
            folder.folderId, std::move(name), File::ToUtf8(folder.rootPath), folder.addedAtUnixSeconds});
    }

    const auto json = glz::write_json(entries);
    return json ? *json : "[]";
}

std::string Engine::GetLibraryScanStatusJson() const
{
    const auto json = glz::write_json(Library::GetInstance().GetScanStatus());
    return json ? *json : R"({"scanning":false})";
}

std::string Engine::DiscoverCastDevicesJson(int timeoutMs) const
{
    const auto discovery = ChromecastDiscovery::DiscoverAndPrint(timeoutMs);

    CastDiscoveryResult payload;
    payload.succeeded = discovery.succeeded;

    std::vector<SeenDevice> seen;
    for (const auto& device : discovery.devices)
    {
        payload.devices.push_back(CastDevice{device.name, device.ipAddress, device.port, device.castId});
        seen.push_back(SeenDevice{DeviceProfiles::ChromecastKey(device.castId), device.name});
    }
    DeviceProfiles::Remember(seen);

    const auto json = glz::write_json(payload);
    return json ? *json : R"({"devices":[],"succeeded":false})";
}

std::string Engine::QueryCastPlaybackStatusJson(
    const std::string& ipAddress, int port, int timeoutMs) const
{
    const auto status = ChromecastStatus::Query(ipAddress, port, timeoutMs);

    CastPlaybackStatus payload;
    payload.state = ToString(status.state);
    payload.appDisplayName = status.appDisplayName;
    payload.mediaTitle = status.mediaTitle;
    payload.currentTimeSeconds = status.currentTimeSeconds;
    payload.durationSeconds = FinishedConversionDuration(status).value_or(status.durationSeconds);
    payload.tvDurationSeconds = status.durationSeconds;
    payload.isFromThisServer = status.isFromThisServer && !PlaysAnotherOwnersStream(status);
    payload.hasMediaInfo = !status.contentUrl.empty();
    payload.fastHash = StreamFastHash(status);
    if (payload.fastHash.empty())
    {
        // A peer's stream: through this server's relay, or straight from
        // the peer, which this server handed out all the same.
        payload.fastHash = impl->remoteCalls.EntryForUrl(status.contentUrl);
        payload.isFromThisServer = payload.isFromThisServer || !payload.fastHash.empty();
    }
    payload.idleReason = status.idleReason;

    CastStatusLog::GetInstance().OnStatus(DeviceName(ipAddress, port), payload);
    NoteSessionActivity(impl->session, payload);

    const auto json = glz::write_json(payload);
    return json ? *json : "{}";
}

std::string Engine::PlayCastDevice(const std::string& ipAddress, int port, int timeoutMs) const
{
    return LogCastCommand(ipAddress, port, "Play", ChromecastControl::Play(ipAddress, port, timeoutMs));
}

std::string Engine::PauseCastDevice(const std::string& ipAddress, int port, int timeoutMs) const
{
    return LogCastCommand(ipAddress, port, "Pause", ChromecastControl::Pause(ipAddress, port, timeoutMs));
}

std::string Engine::StopCastDevice(const std::string& ipAddress, int port, int timeoutMs) const
{
    return LogCastCommand(ipAddress, port, "Stop", ChromecastControl::Stop(ipAddress, port, timeoutMs));
}

std::string Engine::SeekCastDevice(
    const std::string& ipAddress, int port, double positionSeconds, int timeoutMs) const
{
    // The user moved the app's playback — don't hold back the next reports
    // waiting for a resume point they've chosen to leave.
    if (const auto stream = StreamManager::GetInstance().GetStream(StreamOwner::App()))
    {
        PlaybackHistory::GetInstance().ClearPendingResume(stream->record.fastHash);
    }

    return LogCastCommand(ipAddress, port, std::format("Seek to {:.1f}", positionSeconds),
        ChromecastControl::Seek(ipAddress, port, positionSeconds, timeoutMs));
}


namespace
{

// Before a LOAD of a local file: keeps the subtitle tracks this server can
// serve, starts the resume window, and returns the cover's URL.
std::string PrepareLocalLoad(const std::string& fastHash, const std::string& contentUrl,
    std::vector<CastSubtitleTrackRef>& subtitleTracks, int& activeSubtitleTrackIndex, double startTimeSeconds)
{
    std::erase_if(subtitleTracks, [&fastHash](const CastSubtitleTrackRef& track)
        { return !EngineStreams::SubtitleTrackCanBeServed(StreamOwner::App(), fastHash, track.index); });

    // The receiver rejects a LOAD whose activeTrackIds names a track it
    // wasn't given, so playback would stop instead of just lacking
    // subtitles - play without them instead.
    if (activeSubtitleTrackIndex >= 0 &&
        !std::ranges::contains(subtitleTracks, activeSubtitleTrackIndex, &CastSubtitleTrackRef::index))
    {
        Log::Warning(LogCategory::Subtitles, "subtitle track {} can't be served for {}; loading without subtitles",
            activeSubtitleTrackIndex, fastHash);
        activeSubtitleTrackIndex = -1;
    }

    PlaybackHistory::GetInstance().BeginSession(fastHash, startTimeSeconds);
    return EngineStreams::CoverUrl(contentUrl, fastHash);
}

}  // namespace

std::string Engine::LoadCastDevice(const std::string& ipAddress, int port,
    const std::string& contentUrl, const std::string& contentType, const std::string& title,
    const std::string& fastHash, const std::string& subtitleTracksJson, int activeSubtitleTrackIndex,
    double startTimeSeconds, int timeoutMs) const
{
    std::vector<CastSubtitleTrackRef> subtitleTracks;
    // Malformed/empty input just means "no subtitle tracks to declare".
    if (glz::read_json(subtitleTracks, subtitleTracksJson))
    {
        subtitleTracks.clear();
    }

    const auto coverUrl = EngineRemote::Is(fastHash)
                              ? impl->remoteCalls.PrepareLoad(
                                    fastHash, contentUrl, subtitleTracks, activeSubtitleTrackIndex, startTimeSeconds)
                              : PrepareLocalLoad(
                                    fastHash, contentUrl, subtitleTracks, activeSubtitleTrackIndex, startTimeSeconds);

    const auto result = ChromecastControl::Load(ipAddress, port, contentUrl, contentType, title, subtitleTracks,
        activeSubtitleTrackIndex, coverUrl, startTimeSeconds, timeoutMs);
    return LogCastCommand(ipAddress, port,
        std::format("LOAD {} ({}) start={:.1f} subtitle={} declared={}", title, fastHash, startTimeSeconds,
            DescribeSubtitleTrack(activeSubtitleTrackIndex), subtitleTracks.size()),
        result);
}

std::string Engine::SetCastSubtitleTrack(const std::string& ipAddress, int port,
    const std::string& fastHash, int subtitleTrackIndex, int timeoutMs) const
{
    const auto command = std::format("subtitle track {} for {}", DescribeSubtitleTrack(subtitleTrackIndex), fastHash);
    const auto servable = [&] {
        return EngineRemote::Is(fastHash) ? impl->remoteCalls.CanServeSubtitle(fastHash, subtitleTrackIndex)
                                          : EngineStreams::SubtitleTrackCanBeServed(StreamOwner::App(), fastHash, subtitleTrackIndex);
    };
    if (subtitleTrackIndex >= 0 && !servable())
    {
        Log::Info(LogCategory::Cast, "{} not sent to {}: TrackNotAvailable", command, DeviceName(ipAddress, port));
        return "TrackNotAvailable";
    }

    return LogCastCommand(ipAddress, port, command,
        ChromecastControl::SetActiveSubtitleTrack(ipAddress, port, subtitleTrackIndex, timeoutMs));
}

std::string Engine::FallBackToRelay(const std::string& fastHash, const std::string& deviceKey) const
{
    if (!EngineRemote::Is(fastHash))
    {
        return {};
    }
    return impl->remoteCalls.FallBackToRelay(fastHash, deviceKey).value_or("");
}

std::string Engine::InitiateStreamJson(const std::string& fastHash, const TrackRequest& tracks, PlaylistType playlist,
    const std::string& deviceKey, const StreamDevice& device) const
{
    Log::Info(LogCategory::Stream, "initiate {} audio={} subtitle={} {}{}{}", fastHash,
        DescribeRequested(tracks.audioTrackId, false), DescribeRequested(tracks.subtitleTrackId, true),
        PlaylistName(playlist), deviceKey.empty() ? "" : " for ", deviceKey);

    if (EngineRemote::Is(fastHash))
    {
        impl->conversion.StartedRemote(fastHash);
        const auto remotePayload =
            impl->remoteCalls.Initiate(fastHash, tracks, playlist, deviceKey);
        Log::Info(LogCategory::Stream, "remote stream for {}: {}", fastHash,
            remotePayload.success ? remotePayload.serverUrl + "/stream/" + remotePayload.streamAddress
                                  : remotePayload.error);
        return glz::write_json(remotePayload).value_or("{}");
    }

    impl->conversion.StartedLocal();
    StreamInitiation payload;
    PlaybackEndDetector::GetInstance().BeginSession(fastHash);

    // Opened before the stream starts, so its URLs carry the address and
    // port actually listened on.
    const auto serverUrl = impl->session.Open(StreamOwner::App());
    if (serverUrl)
    {
        payload.serverUrl = *serverUrl;
        EngineStreams::Start(
            payload, StreamOwner::App(), fastHash, tracks, StreamTargets::Resolve(playlist, deviceKey), device);
    }
    else
    {
        payload.error = "noNetwork";
    }

    if (payload.success)
    {
        Log::Info(LogCategory::Stream, "{} conversion for {}: {} audio={} subtitle={}",
            payload.startedNewTranscode ? "started a new" : "reused the running", fastHash, payload.streamAddress,
            payload.audioTrackId, DescribeSubtitleTrack(payload.subtitleTrackId));
    }
    else
    {
        Log::Error(LogCategory::Stream, "no stream started for {}: {}", fastHash, payload.error);
        // Nothing will play: let the session close like after an end.
        impl->session.NotePlaybackEnded(StreamOwner::App());
    }

    const auto json = glz::write_json(payload);
    return json ? *json : "{}";
}

std::string Engine::GetLanguagesJson() const { return Languages::GetLanguagesJson(); }

std::string Engine::GetVideoTranscodeMode() const
{
    return VideoTranscodeModeSetting::ToString(VideoTranscodeModeSetting::Get());
}

void Engine::SetVideoTranscodeMode(const std::string& mode)
{
    if (const auto parsed = VideoTranscodeModeSetting::FromString(mode))
    {
        VideoTranscodeModeSetting::Set(*parsed);
    }
}

std::string Engine::GetEncodingPreset() const
{
    return EncodingPresetSetting::ToString(EncodingPresetSetting::Get());
}

void Engine::SetEncodingPreset(const std::string& preset)
{
    if (const auto parsed = EncodingPresetSetting::FromString(preset))
    {
        EncodingPresetSetting::Set(*parsed);
    }
}

std::string Engine::GetSupportedFormatsJson(PlaylistType playlist) const
{
    auto info = SupportedFormats::Describe(StreamProfiles::Get(playlist));
    info.conversion = MediaBackends::Get().ConversionOptions(playlist);

    // Not-supported codecs must come out as "maxResolution": null, not be
    // dropped.
    const auto json = glz::write<glz::opts{.skip_null_members = false}>(info);
    return json ? *json : "{}";
}

std::vector<std::string> Engine::GetMediaTools() const
{
    return MediaBackends::Get().DescribeTools();
}

void Engine::SetVideoCodecMaxResolution(
    PlaylistType playlist, const std::string& codec, const std::optional<std::string>& maxResolution)
{
    if (!SupportedFormats::IsListedVideoCodec(codec))
    {
        return;
    }

    std::optional<EncodingPresetId> preset;
    if (maxResolution)
    {
        preset = EncodingPresetSetting::FromString(*maxResolution);
        if (!preset)
        {
            return;
        }
    }

    Log::Info(LogCategory::Settings, "{} supported formats: video {} max {}", PlaylistName(playlist), codec,
        maxResolution.value_or("not supported"));
    StreamProfiles::SetVideoCodecMaxResolution(playlist, codec, preset);
}

void Engine::SetAudioCodecSupported(PlaylistType playlist, const std::string& codec, bool supported)
{
    if (SupportedFormats::IsListedAudioCodec(codec))
    {
        Log::Info(LogCategory::Settings, "{} supported formats: audio {} {}", PlaylistName(playlist), codec,
            supported ? "supported" : "not supported");
        StreamProfiles::SetAudioCodecSupported(playlist, codec, supported);
    }
}

void Engine::SetRotationSupported(PlaylistType playlist, bool supported)
{
    Log::Info(LogCategory::Settings, "{} supported formats: rotation {}", PlaylistName(playlist),
        supported ? "supported" : "not supported");
    StreamProfiles::SetRotationSupported(playlist, supported);
}

void Engine::RestoreSupportedFormatDefaults(PlaylistType playlist)
{
    Log::Info(LogCategory::Settings, "{} supported formats: restored defaults", PlaylistName(playlist));
    StreamProfiles::RestoreDefaults(playlist);
}

int Engine::GetStreamStartDelayMs() const
{
    return static_cast<int>(StreamStartDelaySetting::Get().count());
}

// A peer's conversion counts once it reported it: until then a remote
// start gets its full head start (see GetStreamStartDelayMs).
bool Engine::IsStreamStartReady() const { return impl->conversion.IsReady(); }

void Engine::ReportPlaybackProgress(
    const std::string& fastHash, double positionSeconds, int audioTrackId, int subtitleTrackId)
{
    if (EngineRemote::Is(fastHash))
    {
        impl->remoteCalls.ReportProgress(fastHash, positionSeconds, audioTrackId, subtitleTrackId);
        return;
    }
    PlaybackHistory::GetInstance().Report(fastHash, positionSeconds, audioTrackId, subtitleTrackId);
}

double Engine::GetTranscodeProgressPercent() const { return impl->conversion.Status().percent; }

std::string Engine::GetTranscodeStatusJson() const
{
    const auto json = glz::write_json(impl->conversion.Status());
    return json ? *json : R"({"fastHash":"","percent":-1})";
}

double Engine::GetSecondsSinceLastStreamRequest() const
{
    const auto elapsed = StreamActivity::TimeSinceLastRequest();
    return elapsed ? std::chrono::duration<double>(*elapsed).count() : -1.0;
}

std::string Engine::ClassifyCastPlaybackEnd(
    const std::string& fastHash, const std::string& statusJson) const
{
    CastPlaybackStatus status;
    constexpr glz::opts lenientOpts{.error_on_unknown_keys = false};
    if (glz::read<lenientOpts>(status, statusJson))
    {
        return PlaybackEndDetector::ToString(PlaybackEndKind::Unknown);
    }

    const auto end = PlaybackEndDetector::FromCastStatus(
        status.state, status.idleReason,
        status.hasMediaInfo ? std::optional(status.isFromThisServer) : std::nullopt, status.currentTimeSeconds);
    if (EngineRemote::Is(fastHash))
    {
        return PlaybackEndDetector::ToString(impl->remoteCalls.Classify(fastHash, end));
    }
    return NoteIfEnded(impl->session, fastHash, PlaybackEndDetector::GetInstance().Classify(fastHash, end));
}

std::string Engine::ClassifyLocalPlaybackEnd(
    const std::string& fastHash, double positionSeconds, const std::string& endReason) const
{
    const auto end = PlaybackEndDetector::FromLocalEnd(endReason, positionSeconds);
    if (EngineRemote::Is(fastHash))
    {
        return PlaybackEndDetector::ToString(impl->remoteCalls.Classify(fastHash, end));
    }
    return NoteIfEnded(impl->session, fastHash, PlaybackEndDetector::GetInstance().Classify(fastHash, end));
}

void Engine::NotifyPlaybackStoppedByUser(const std::string& fastHash)
{
    Log::Info(LogCategory::PlaybackEnd, "stopped by the user: {}", fastHash);
    if (EngineRemote::Is(fastHash))
    {
        impl->remoteCalls.NoteStoppedByUser(fastHash);
        return;
    }
    PlaybackEndDetector::GetInstance().NotifyStoppedByUser(fastHash);
    NoteIfEnded(impl->session, fastHash, PlaybackEndKind::Stopped);
}



bool Engine::GetAutoplayNextInFolder() const { return AutoplaySetting::Get(); }

void Engine::SetAutoplayNextInFolder(bool enabled) { AutoplaySetting::Set(enabled); }

bool Engine::GetListenOnlyWhileStreaming() const { return ListenModeSetting::GetListenOnlyWhileStreaming(); }

bool Engine::GetOneStreamAtATime() const { return OneStreamSetting::Get(); }

void Engine::SetOneStreamAtATime(bool enabled) { OneStreamSetting::Set(enabled); }

void Engine::SetListenOnlyWhileStreaming(bool enabled)
{
    ListenModeSetting::SetListenOnlyWhileStreaming(enabled);
    impl->session.SetListenOnlyWhileStreaming(enabled);
}

bool Engine::GetDlnaServerEnabled() const { return DlnaServerSetting::Get(); }

void Engine::SetDlnaServerEnabled(bool enabled)
{
    DlnaServerSetting::Set(enabled);
    if (impl->started)
    {
        ApplyDlnaServer(impl->session, impl->dlnaServer, enabled);
    }
}

std::string Engine::GetSettingsFolder() const { return File::ToUtf8(File::getApplicationDataPath()); }

std::string Engine::GetLogsFolder() const
{
    return File::ToUtf8(File::getApplicationDataPath() / Settings::GetStringSetting("streamsFolder").value_or("streams"));
}

void Engine::Log(const std::string& level, const std::string& category, const std::string& message)
{
    // An unknown level is still worth keeping: the message is what matters.
    ::Log::Write(::Log::LevelFromString(level).value_or(LogLevel::Info), category, message);
}

void Engine::ApplyAppVersion(const std::string& version)
{
    ::Log::SetAppVersion(version);
    impl->remote.SetAppVersion(version);
}

Session& Engine::GetSession() { return *impl->appSession; }

RemoteStreaming& Engine::GetRemote() { return impl->remote; }

const RemoteStreaming& Engine::GetRemote() const { return impl->remote; }

}  // namespace mango
