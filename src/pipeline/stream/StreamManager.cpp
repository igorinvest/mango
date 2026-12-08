#include "StreamManager.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <print>
#include <vector>

#include "../../configuration/StreamStartDelay.hpp"
#include "../../file/File.hpp"
#include "../../file/Json.hpp"
#include "../../log/Log.hpp"
#include "../../media/MediaBackend.hpp"
#include "../MediaInfo.hpp"
#include "../StreamId.hpp"
#include "StreamDescription.hpp"
#include "StreamFolders.hpp"
#include "pipeline/stream/StreamOutputLayout.hpp"
#include "subtitles/SubtitleExtractor.hpp"
#include "target/StreamTargetResolver.hpp"

namespace
{
const std::string streamStateFileName = "stream_state.json";

// Advisory only — the master playlist only ever has one video/audio
// variant, so no ABR selection depends on it being exact.
constexpr int64_t kAdvisoryBandwidth = 5'000'000;

std::string SubtitleRenditionLine(const SubtitleTrack& subtitleTrack)
{
    const std::string name = !subtitleTrack.title.empty() ? subtitleTrack.title
        : !subtitleTrack.language.empty()                ? subtitleTrack.language
                                                         : "Subtitles";
    const std::string language = subtitleTrack.language.empty() ? "und" : subtitleTrack.language;

    return std::format(
        R"(#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="{}",LANGUAGE="{}",DEFAULT=YES,AUTOSELECT=YES,URI="{}")"
        "\n",
        name, language, StreamOutputLayout::kHlsSubtitlePlaylistName);
}
}  // namespace

// Must have external linkage (not in the anonymous namespace above) — Glaze's
// reflection mangles the type name, which requires linkage.
struct SavedStream
{
    std::string owner;
    StreamDevice device;
    FileRecord fileRecord;
    std::string streamId;
    // Relative to StreamFolders::Root(), so a moved app-data folder still
    // works.
    std::string streamFolder;
    std::optional<TrackList> trackList;
    std::optional<StreamTarget> target;
    bool transcodeCompleted = false;
    // 0 in state files from before: then the launch counts as its use.
    std::int64_t lastUsedUnixSeconds = 0;
};

struct StreamManagerState
{
    std::vector<SavedStream> streams;
};

// Reads state files of every version: before several streams, one stream
// in the current* fields.
struct StreamManagerStateAnyVersion
{
    std::vector<SavedStream> streams;

    std::optional<FileRecord> currentFileRecord;
    // Empty in state files written before stream IDs existed.
    std::string currentStreamId;
    std::optional<TrackList> currentTrackList;
    std::optional<StreamTarget> currentTarget;
    bool transcodeCompleted = false;
    // Empty in state files from before folders per device: then
    // Root()/<fastHash>.
    std::string currentStreamFolder;
    StreamDevice currentDevice;
};

namespace
{

std::vector<SavedStream> SavedStreams(StreamManagerStateAnyVersion state)
{
    if (state.currentFileRecord)
    {
        const auto folder = state.currentStreamFolder.empty() ? state.currentFileRecord->fastHash
                                                              : state.currentStreamFolder;
        state.streams.push_back(SavedStream{.owner = StreamOwner::App().key,
            .device = state.currentDevice,
            .fileRecord = *state.currentFileRecord,
            .streamId = state.currentStreamId,
            .streamFolder = folder,
            .trackList = state.currentTrackList,
            .target = state.currentTarget,
            .transcodeCompleted = state.transcodeCompleted});
    }
    return std::move(state.streams);
}

std::int64_t ToUnixSeconds(std::chrono::system_clock::time_point time)
{
    return std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count();
}

std::chrono::system_clock::time_point LastUsedOf(const SavedStream& saved)
{
    return saved.lastUsedUnixSeconds > 0
               ? std::chrono::system_clock::time_point(std::chrono::seconds(saved.lastUsedUnixSeconds))
               : std::chrono::system_clock::now();
}

SavedStream ToSaved(const StreamInfo& info, std::chrono::system_clock::time_point lastUsed)
{
    return SavedStream{.owner = info.owner.key,
        .device = info.device,
        .fileRecord = info.record,
        .streamId = info.streamId,
        .streamFolder = File::ToUtf8(info.folder.lexically_relative(StreamFolders::Root())),
        .trackList = info.trackList,
        .target = info.target,
        .transcodeCompleted = info.completed,
        .lastUsedUnixSeconds = ToUnixSeconds(lastUsed)};
}

std::string FastHashOf(const StreamInfo& info) { return info.record.fastHash; }

}  // namespace

StreamManager& StreamManager::GetInstance()
{
    // Guaranteed to be destroyed and instantiated on first use
    static StreamManager instance;
    return instance;
}

StreamManager::StreamManager()
{
    LoadState();
    CleanUpFolders();
    m_progressThread = std::jthread([this](const std::stop_token& stop) { ProgressLoop(stop); });
    m_cleanupThread = std::jthread([this](const std::stop_token& stop) { CleanUpLoop(stop); });
}

void StreamManager::CleanUpFolders()
{
    const std::lock_guard cleaning(m_cleanupMutex);
    StreamFolders::Cleanup cleanup;
    {
        // A start creates its folder and adds its stream under m_mutex, so
        // the plan never sees a folder whose stream isn't listed yet.
        const std::lock_guard lock(m_mutex);
        cleanup = StreamFolders::PlanCleanup(StreamFolders::Root(), FoldersLocked());
    }
    StreamFolders::CleanUp(cleanup);
}

void StreamManager::CleanUpFoldersLater()
{
    {
        const std::lock_guard lock(m_cleanupRequestMutex);
        m_cleanupWanted = true;
    }
    m_cleanupRequested.notify_one();
}

void StreamManager::CleanUpLoop(const std::stop_token& stop)
{
    while (true)
    {
        {
            std::unique_lock lock(m_cleanupRequestMutex);
            if (!m_cleanupRequested.wait(lock, stop, [this] { return m_cleanupWanted; }))
            {
                return;
            }
            m_cleanupWanted = false;
        }
        CleanUpFolders();
    }
}

void StreamManager::LoadState()
{
    const auto statePath = File::getApplicationDataPath() / streamStateFileName;

    // Lenient for the same reason as Library::LoadFileCache — the saved
    // FileRecord may predate PlaybackHistory.
    auto state = Json::ReadJsonFromFileLenient<StreamManagerStateAnyVersion>(statePath);
    if (!state)
    {
        return;
    }

    for (auto& saved : SavedStreams(std::move(*state)))
    {
        const auto folder = StreamFolders::Root() / File::FromUtf8(saved.streamFolder);

        // A state file from before targets were saved can't be compared with
        // a new request, so it's never reused: the next Play restarts anyway.
        // An unfinished conversion can't survive a restart: its partial
        // segments can never be completed, so they're discarded, like a
        // stream unused for a week - by the clean-up right after, as for any
        // stopped stream.
        const auto lastUsed = LastUsedOf(saved);
        if (!saved.transcodeCompleted || !saved.target || lastUsed < std::chrono::system_clock::now() - kUnusedFor)
        {
            continue;
        }

        Restore(StreamInfo{.owner = StreamOwner{saved.owner},
            .device = saved.device,
            .record = saved.fileRecord,
            // Kept, so a TV still playing it from before the relaunch keeps
            // loading segments under the same URL.
            .streamId = saved.streamId.empty() ? StreamId::Generate() : saved.streamId,
            .folder = folder,
            .trackList = saved.trackList.value_or(TrackList{}),
            .target = saved.target,
            .completed = true},
            lastUsed);
    }
}

void StreamManager::Restore(StreamInfo info, std::chrono::system_clock::time_point lastUsed)
{
    // The profile's playlist isn't serialized (see glz::meta<StreamProfile>).
    info.target->profile.playlist = info.target->playlist;

    // Kept appending to the log it had before the relaunch.
    Log::OpenStreamLog(info.streamId, info.folder,
        StreamDescription::Stream(info.record, info.trackList, *info.target) + " (restored after relaunch)");
    const Log::StreamScope scope(info.streamId);
    Log::Info(LogCategory::Stream, "restored finished stream {} after relaunch", info.record.fastHash);

    const auto key = info.owner.key;
    m_streams.insert_or_assign(key, Stream{.info = std::move(info), .lastUsed = lastUsed});
}

void StreamManager::SaveStateLocked()
{
    auto applicationFolder = File::getApplicationDataPath();
    std::filesystem::create_directories(applicationFolder);

    StreamManagerState state;
    for (const auto& [key, stream] : m_streams)
    {
        state.streams.push_back(ToSaved(stream.info, stream.lastUsed));
    }
    Json::SaveJsonToFile(applicationFolder / streamStateFileName, state);
}

std::vector<std::filesystem::path> StreamManager::FoldersLocked() const
{
    std::vector<std::filesystem::path> folders;
    for (const auto& [key, stream] : m_streams)
    {
        folders.push_back(stream.info.folder);
    }
    return folders;
}

StreamManager::Stream* StreamManager::FindLocked(const StreamOwner& owner)
{
    const auto found = m_streams.find(owner.key);
    return found != m_streams.end() ? &found->second : nullptr;
}

StreamManager::Stream* StreamManager::FindByIdLocked(const std::string& streamId)
{
    if (streamId.empty())
    {
        return nullptr;
    }
    const auto found =
        std::ranges::find_if(m_streams, [&](const auto& item) { return item.second.info.streamId == streamId; });
    return found != m_streams.end() ? &found->second : nullptr;
}

std::optional<StreamInfo> StreamManager::GetStream(const StreamOwner& owner)
{
    std::lock_guard lock(m_mutex);
    const auto* stream = FindLocked(owner);
    return stream ? std::optional(stream->info) : std::nullopt;
}

std::optional<FoundStream> StreamManager::FindStream(const std::string& streamId)
{
    std::lock_guard lock(m_mutex);
    auto* stream = FindByIdLocked(streamId);
    if (!stream)
    {
        return std::nullopt;
    }
    stream->lastUsed = std::chrono::system_clock::now();
    return stream->info;
}

bool StreamManager::HasStreamFailed(const std::string& streamId)
{
    std::lock_guard lock(m_mutex);
    const auto* stream = FindByIdLocked(streamId);
    return stream && stream->info.failed;
}

void StreamManager::NoteDevice(const StreamOwner& owner, const StreamDevice& device)
{
    std::lock_guard lock(m_mutex);
    auto* stream = FindLocked(owner);
    if (!stream)
    {
        return;
    }
    stream->lastUsed = std::chrono::system_clock::now();
    if (device == stream->info.device)
    {
        return;
    }
    const Log::StreamScope scope(stream->info.streamId);
    Log::Info(LogCategory::Stream, "now playing on {}", StreamFolders::DeviceFolderName(device));
    stream->info.device = device;
    SaveStateLocked();
}

std::optional<double> StreamManager::GetTranscodeProgressPercent(const StreamOwner& owner)
{
    std::lock_guard lock(m_mutex);
    const auto* stream = FindLocked(owner);

    // A dead conversion reports as "nothing streaming", so the native apps
    // drop its stuck progress instead of showing it forever.
    if (!stream || stream->info.failed)
    {
        return std::nullopt;
    }
    return PercentOf(*stream);
}

std::vector<StreamProgress> StreamManager::GetStreamProgress()
{
    std::lock_guard lock(m_mutex);
    std::vector<StreamProgress> streams;
    for (const auto& [streamId, stream] : m_streams)
    {
        if (stream.info.failed)
        {
            continue;
        }
        const double converted = stream.info.completed ? static_cast<double>(stream.info.record.mediaInfo.durationSec)
                                                       : stream.progressSeconds.value_or(0.0);
        streams.push_back({.info = stream.info, .convertedSeconds = converted});
    }
    return streams;
}

double StreamManager::PercentOf(const Stream& stream)
{
    // 100 regardless of the last progress report, which can lag the source
    // duration slightly.
    if (stream.info.completed)
    {
        return 100.0;
    }

    const auto durationSec = stream.info.record.mediaInfo.durationSec;
    if (durationSec <= 0 || !stream.progressSeconds)
    {
        return 0.0;
    }
    return std::clamp((*stream.progressSeconds / static_cast<double>(durationSec)) * 100.0, 0.0, 100.0);
}

void StreamManager::LogProgress(Stream& stream, double percent)
{
    const int decile = static_cast<int>(percent / 10.0);
    if (decile <= stream.loggedProgressDecile)
    {
        return;
    }

    stream.loggedProgressDecile = decile;
    const Log::StreamScope scope(stream.info.streamId);
    Log::Debug(LogCategory::Transcode, "progress {:.0f}% of {}", percent, FastHashOf(stream.info));
}

// ---- Progress events ----------------------------------------------------------

int StreamManager::AddProgressListener(ProgressListener listener)
{
    std::lock_guard lock(m_eventMutex);
    const int id = m_nextListenerId++;
    m_listeners.emplace(id, std::move(listener));
    return id;
}

void StreamManager::RemoveProgressListener(int id)
{
    // Events go out with m_eventMutex held: none is still running after.
    std::lock_guard lock(m_eventMutex);
    m_listeners.erase(id);
}

ConversionProgressEvent StreamManager::EventOf(const Stream& stream)
{
    return {.streamId = stream.info.streamId,
        .owner = stream.info.owner,
        .fastHash = stream.info.record.fastHash,
        .percent = PercentOf(stream),
        .completed = stream.info.completed,
        .failed = stream.info.failed,
        .removed = false,
        .inFolder = !stream.info.record.folderLocations.empty()};
}

void StreamManager::OnConversionProgress(const std::string& streamId, double convertedSeconds)
{
    ConversionProgressEvent event;
    {
        std::lock_guard lock(m_mutex);
        auto* stream = FindByIdLocked(streamId);
        // A late report after the end changes nothing.
        if (!stream || stream->info.completed || stream->info.failed)
        {
            return;
        }
        stream->progressSeconds = convertedSeconds;
        event = EventOf(*stream);
        LogProgress(*stream, event.percent);
    }
    Announce(event);
}

void StreamManager::Announce(const ConversionProgressEvent& event)
{
    const double readyPercent = StreamStartDelaySetting::ReadyPercent();
    std::lock_guard lock(m_eventMutex);
    if (m_throttle.Offer(event, readyPercent, ProgressThrottle::Clock::now()))
    {
        DispatchLocked(event);
    }
    else
    {
        m_heldChanged = true;
        m_eventWake.notify_all();
    }
    if (event.removed)
    {
        m_throttle.Forget(event.streamId);
    }
}

void StreamManager::DispatchLocked(const ConversionProgressEvent& event)
{
    for (const auto& [id, listener] : m_listeners)
    {
        listener(event);
    }
}

void StreamManager::ProgressLoop(const std::stop_token& stop)
{
    std::unique_lock lock(m_eventMutex);
    while (!stop.stop_requested())
    {
        m_heldChanged = false;
        if (const auto next = m_throttle.NextDue())
        {
            m_eventWake.wait_until(lock, stop, *next, [this] { return m_heldChanged; });
        }
        else
        {
            m_eventWake.wait(lock, stop, [this] { return m_heldChanged; });
        }
        for (const auto& event : m_throttle.TakeDue(ProgressThrottle::Clock::now()))
        {
            DispatchLocked(event);
        }
    }
}

std::expected<std::string, ConversionError> StreamManager::StartStream(const StreamOwner& owner,
    const FileRecord& fileRecord, const TrackList& trackList, const StreamTarget& target,
    const StreamDevice& device)
{
    std::lock_guard lock(m_mutex);

    if (FindLocked(owner))
    {
        Log::Error(LogCategory::Stream, "StartStream refused for {}: {} still has a stream", fileRecord.fastHash,
            owner.key);
        return std::unexpected(ConversionError::Unknown);
    }

    const auto streamId = StreamId::Generate();
    const auto streamFolder = StreamFolders::For(streamId, device);
    if (!File::CreateDirectoryPath(streamFolder).has_value())
    {
        Log::Error(LogCategory::Stream, "StartStream: can't create {}", File::ToUtf8(streamFolder));
        return std::unexpected(ConversionError::OutputFailed);
    }

    // The folder exists from here on, so this stream's lines go into it.
    Log::OpenStreamLog(streamId, streamFolder, StreamDescription::Stream(fileRecord, trackList, target));
    const Log::StreamScope scope(streamId);
    Log::Info(LogCategory::Stream, "for {} on {}", owner.key, StreamFolders::DeviceFolderName(device));

    const auto muxedTrackList = MuxedTracks(trackList, target.profile);

    // Written before the conversion starts: stopping a started one here
    // would wait for its exit callback, which needs m_mutex.
    if (target.playlist == PlaylistType::HLS &&
        !WriteHlsMasterPlaylist(streamFolder, target.profile, muxedTrackList.subtitleTrack))
    {
        Log::Error(LogCategory::Stream, "StartStream: failed to write the HLS master playlist");
        Log::CloseStreamLog(streamId);
        return std::unexpected(ConversionError::OutputFailed);
    }

    auto conversion = StartConversionLocked(streamId, fileRecord, muxedTrackList, target, streamFolder);
    if (!conversion)
    {
        Log::CloseStreamLog(streamId);
        return std::unexpected(conversion.error());
    }

    m_streams.insert_or_assign(owner.key, Stream{.info = StreamInfo{.owner = owner,
                                                     .device = device,
                                                     .record = fileRecord,
                                                     .streamId = streamId,
                                                     .folder = streamFolder,
                                                     .trackList = trackList,
                                                     .target = target},
                                              .conversion = std::move(*conversion)});
    SaveStateLocked();
    return streamId;
}

TrackList StreamManager::MuxedTracks(const TrackList& trackList, const StreamProfile& profile)
{
    // The DASH muxer cannot embed subtitles correctly (they end up muxed as a
    // broken audio-like stream), so for sidecar-subtitle profiles the main
    // conversion never sees the subtitle track at all — it's extracted
    // separately by SubtitleExtractor.
    auto muxed = trackList;
    if (!profile.MuxesSubtitles())
    {
        muxed.subtitleTrack = std::nullopt;
    }
    return muxed;
}

std::expected<std::unique_ptr<Conversion>, ConversionError> StreamManager::StartConversionLocked(
    const std::string& streamId, const FileRecord& fileRecord, const TrackList& muxedTrackList,
    const StreamTarget& target, const std::filesystem::path& streamFolder)
{
    const auto targetSpecs = StreamTargetResolver::Resolve(muxedTrackList.videoTrack,
        muxedTrackList.audioTrack, muxedTrackList.subtitleTrack, target);

    const ConversionRequest request{.file = fileRecord,
        .tracks = muxedTrackList,
        .targets = targetSpecs,
        .profile = target.profile,
        .outputFolder = streamFolder,
        .onProgress = [this, streamId](double seconds) { OnConversionProgress(streamId, seconds); }};

    auto conversion = MediaBackends::Get().StartConversion(
        request, [this, streamId](ConversionResult result) { OnConversionExit(streamId, result); });
    if (!conversion)
    {
        Log::Error(LogCategory::Transcode, "conversion not started: {}",
            ConversionErrors::ToString(conversion.error()));
        return std::unexpected(conversion.error());
    }

    Log::Info(LogCategory::Transcode, "started {}: {} ({})", fileRecord.fastHash,
        StreamDescription::Specs(targetSpecs), StreamDescription::Target(target));
    return std::move(*conversion);
}

std::optional<StreamInfo> StreamManager::DetachConversion(
    const StreamOwner& owner, std::unique_ptr<Conversion>& conversion)
{
    std::lock_guard lock(m_mutex);
    auto* stream = FindLocked(owner);
    if (!stream)
    {
        return std::nullopt;
    }
    conversion = std::move(stream->conversion);
    return stream->info;
}

void StreamManager::StopStream(const StreamOwner& owner)
{
    std::unique_ptr<Conversion> conversion;
    const auto info = DetachConversion(owner, conversion);
    if (!info)
    {
        return;
    }

    // Still writing sidecars into the folder about to be cleaned below.
    SubtitleExtractor::Cancel(info->folder);

    // Without m_mutex: stopping waits for the exit callback, which takes it.
    if (conversion)
    {
        const Log::StreamScope scope(info->streamId);
        conversion->Stop();
        conversion.reset();
    }

    RemoveStream(owner, info->streamId);
}

void StreamManager::RemoveStream(const StreamOwner& owner, const std::string& streamId)
{
    ConversionProgressEvent event;
    {
        // Server threads read the streams on every request (see FindStream).
        std::lock_guard lock(m_mutex);
        auto* stream = FindLocked(owner);
        if (!stream || stream->info.streamId != streamId)
        {
            return;
        }

        {
            const Log::StreamScope scope(streamId);
            Log::Info(LogCategory::Stream, "stopped {}", FastHashOf(stream->info));
        }

        event = EventOf(*stream);
        event.removed = true;

        // Closed now: the clean-up can't delete the folder while a file in
        // it is open (Windows).
        Log::CloseStreamLog(streamId);
        m_streams.erase(owner.key);
        SaveStateLocked();
    }
    Announce(event);
}

void StreamManager::StopUnusedStreams() { StopStreamsUnusedSince(std::chrono::system_clock::now() - kUnusedFor); }

void StreamManager::StopStreamsUnusedSince(std::chrono::system_clock::time_point cutoff)
{
    std::vector<StreamOwner> unused;
    {
        std::lock_guard lock(m_mutex);
        for (const auto& [key, stream] : m_streams)
        {
            if (stream.lastUsed < cutoff)
            {
                unused.push_back(stream.info.owner);
            }
        }
    }

    for (const auto& owner : unused)
    {
        Log::Info(LogCategory::Stream, "{}'s stream unused for a week: stopping it", owner.key);
        StopStream(owner);
    }
}

void StreamManager::StopAllStreams()
{
    std::vector<StreamOwner> owners;
    {
        std::lock_guard lock(m_mutex);
        for (const auto& [key, stream] : m_streams)
        {
            owners.push_back(stream.info.owner);
        }
    }
    for (const auto& owner : owners)
    {
        StopStream(owner);
    }
}

void StreamManager::StopUnfinishedStreams()
{
    std::vector<StreamOwner> unfinished;
    {
        std::lock_guard lock(m_mutex);
        for (const auto& [key, stream] : m_streams)
        {
            if (!stream.info.completed)
            {
                unfinished.push_back(stream.info.owner);
            }
        }
    }
    for (const auto& owner : unfinished)
    {
        StopStream(owner);
    }
}

void StreamManager::StopOtherStreams(const StreamOwner& owner)
{
    std::vector<StreamOwner> others;
    {
        std::lock_guard lock(m_mutex);
        for (const auto& [key, stream] : m_streams)
        {
            if (stream.info.owner != owner)
            {
                others.push_back(stream.info.owner);
            }
        }
    }
    for (const auto& other : others)
    {
        Log::Info(LogCategory::Stream, "one video at a time: stopping {}'s stream", other.key);
        StopStream(other);
    }
}

void StreamManager::OnConversionExit(const std::string& streamId, ConversionResult result)
{
    ConversionProgressEvent event;
    {
        std::lock_guard lock(m_mutex);
        auto* stream = FindByIdLocked(streamId);
        if (!stream)
        {
            return;
        }

        auto& info = stream->info;
        info.completed = result.has_value();
        // Also set when StopStream stops it on purpose — harmless, as the
        // stream is removed right after.
        info.failed = !result.has_value();
        info.error = result ? std::nullopt : std::optional(result.error());

        const Log::StreamScope scope(streamId);
        LogConversionExit(info, result);
        SaveStateLocked();
        event = EventOf(*stream);
    }
    Announce(event);
}

void StreamManager::LogConversionExit(const StreamInfo& info, const ConversionResult& result)
{
    if (result)
    {
        Log::Info(LogCategory::Transcode, "finished {} (duration {} s)", FastHashOf(info),
            info.record.mediaInfo.durationSec);
        return;
    }

    if (result.error() == ConversionError::Cancelled)
    {
        Log::Info(LogCategory::Transcode, "cancelled {}", FastHashOf(info));
        return;
    }

    Log::Error(LogCategory::Transcode, "failed {}: {} - see ffmpeg.log next to this log", FastHashOf(info),
        ConversionErrors::ToString(result.error()));
}

bool StreamManager::WriteHlsMasterPlaylist(const std::filesystem::path& streamFolder,
    const StreamProfile& profile, const std::optional<SubtitleTrack>& subtitleTrack)
{
    std::string playlist = "#EXTM3U\n#EXT-X-VERSION:6\n";

    // The media playlist has no #EXT-X-ENDLIST until the conversion
    // finishes, and without a start point a player (AVPlayer, and the TV
    // over AirPlay) begins such a playlist near its live edge — wherever
    // the conversion currently is — instead of at 0. Resuming further in is
    // still the client's seek.
    playlist += "#EXT-X-START:TIME-OFFSET=0,PRECISE=YES\n";

    if (subtitleTrack)
    {
        playlist += SubtitleRenditionLine(*subtitleTrack);
    }

    playlist += "#EXT-X-STREAM-INF:BANDWIDTH=" + std::to_string(kAdvisoryBandwidth);
    if (subtitleTrack)
    {
        playlist += R"(,SUBTITLES="subs")";
    }
    playlist += "\n" + std::string(StreamOutputLayout::kHlsMediaPlaylistName) + "\n";

    std::ofstream file(streamFolder / (profile.defaultFileName + profile.defaultExtension),
        std::ios::binary | std::ios::trunc);
    if (!file)
    {
        return false;
    }

    file << playlist;
    return static_cast<bool>(file);
}
