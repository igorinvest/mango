#pragma once
#include <chrono>
#include <condition_variable>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include "profiles/StreamProfile.hpp"
#include "target/StreamDevice.hpp"
#include "target/StreamOwner.hpp"
#include "target/StreamTarget.hpp"
#include "target/StreamTargetSpecs.hpp"
#include "../../media/MediaJob.hpp"
#include "../library/FileRecord.hpp"
#include "../MediaInfo.hpp"

// One running (or finished) stream, as a copy: what it plays, where it's
// served from and how its conversion is doing.
struct StreamInfo
{
    StreamOwner owner;
    StreamDevice device;
    FileRecord record;
    // The random ID it's served under (see StreamId).
    std::string streamId;
    std::filesystem::path folder;
    TrackList trackList;
    // What it was made with. std::nullopt for a stream restored from a
    // state file written before targets were saved - never reused.
    std::optional<StreamTarget> target;
    // The conversion ran to the end: the manifest is final and every
    // segment exists.
    bool completed = false;
    // The conversion ended with an error: the stream can never be
    // completed, so it's restarted rather than reused.
    bool failed = false;
    std::optional<ConversionError> error = std::nullopt;
};

// What FindStream finds.
using FoundStream = StreamInfo;

// The streams: at most one per owner (see StreamOwner), each in its
// device's folder (see StreamFolders) with its own conversion and log. An
// owner's stream stays until the owner starts another, or until it goes a
// week unused (see StopUnusedStreams). Stopping deletes nothing: a stopped
// stream's files go at the next clean-up (see CleanUpFolders).
class StreamManager
{
   public:
    // Global access point to the single instance
    static StreamManager& GetInstance();

    StreamManager(const StreamManager&) = delete;
    StreamManager& operator=(const StreamManager&) = delete;
    StreamManager(StreamManager&&) = delete;
    StreamManager& operator=(StreamManager&&) = delete;

    // Starts owner's stream in device's folder. Returns its stream ID, or
    // why nothing started. Refused while owner still has one: StopStream
    // first.
    std::expected<std::string, ConversionError> StartStream(const StreamOwner& owner,
        const FileRecord& fileRecord, const TrackList& trackList, const StreamTarget& target,
        const StreamDevice& device);

    // owner's stream is reused for device: it stays in its folder, and its
    // log says where it plays now.
    void NoteDevice(const StreamOwner& owner, const StreamDevice& device);

    // Stops owner's stream; its files stay until the next clean-up. No-op
    // without one.
    void StopStream(const StreamOwner& owner);

    // Stops every stream no one has fetched, reused or started for a week:
    // the last stream of a device that never comes back (a TV with a new IP
    // address, a removed peer).
    void StopUnusedStreams();

    // StopUnusedStreams' rule, with the cutoff passed in (tests).
    void StopStreamsUnusedSince(std::chrono::system_clock::time_point cutoff);

    // Quitting.
    void StopAllStreams();

    // Every stream but owner's: "one video at a time" (see
    // OneStreamSetting).
    void StopOtherStreams(const StreamOwner& owner);

    // Deletes the stopped streams' files (see StreamFolders::PlanCleanup):
    // decided under the lock, deleted outside it, so a stream starting
    // meanwhile - always in a new folder - is never touched. Waits for the
    // deleting: launch, quit, tests.
    void CleanUpFolders();

    // CleanUpFolders on the clean-up thread: after a start, so nobody waits
    // for it.
    void CleanUpFoldersLater();

    // owner's stream; std::nullopt when it has none.
    std::optional<StreamInfo> GetStream(const StreamOwner& owner);

    // Any owner's stream with this ID, otherwise std::nullopt - so a
    // stopped or replaced stream's URLs stop working. Counts as a use (see
    // StopUnusedStreams).
    std::optional<FoundStream> FindStream(const std::string& streamId);

    // Whether streamId's conversion ended with an error; false for an
    // unknown ID.
    bool HasStreamFailed(const std::string& streamId);

    // How much of owner's stream's source file is fully converted, as a
    // percentage of its duration (0-100). 100 once completed. std::nullopt
    // when owner has no stream, or its conversion failed.
    std::optional<double> GetTranscodeProgressPercent(const StreamOwner& owner);

   private:
    struct Stream
    {
        StreamInfo info;
        std::unique_ptr<Conversion> conversion = nullptr;
        int loggedProgressDecile = -1;
        // Started, reused or fetched.
        std::chrono::system_clock::time_point lastUsed = std::chrono::system_clock::now();
    };

    static constexpr auto kUnusedFor = std::chrono::days(7);

    StreamManager();
    ~StreamManager() = default;

    // The clean-up thread: a CleanUpFolders per request.
    void CleanUpLoop(const std::stop_token& stop);

    // The tracks the main conversion muxes: a sidecar-subtitle profile's
    // subtitle track is left out.
    [[nodiscard]] static TrackList MuxedTracks(const TrackList& trackList, const StreamProfile& profile);

    // Resolves the specs and starts the backend conversion, writing into
    // streamFolder. Called with m_mutex held.
    std::expected<std::unique_ptr<Conversion>, ConversionError> StartConversionLocked(const std::string& streamId,
        const FileRecord& fileRecord, const TrackList& muxedTrackList, const StreamTarget& target,
        const std::filesystem::path& streamFolder);

    // Hand-writes the HLS master playlist (the profile's entry file)
    // referencing the backend's video/audio media playlist plus, when
    // subtitleTrack is set, its companion WebVTT playlist (see
    // StreamOutputLayout). Written here rather than by the backend because
    // ffmpeg can't write one that carries a WebVTT rendition (its webvtt
    // muxer rejects a second subtitle stream, and a subtitle-only variant
    // stream fails outright even alone).
    static bool WriteHlsMasterPlaylist(const std::filesystem::path& streamFolder,
        const StreamProfile& profile, const std::optional<SubtitleTrack>& subtitleTrack);

    void LoadState();
    // Restores a finished stream from the state file.
    void Restore(StreamInfo info, std::chrono::system_clock::time_point lastUsed);
    void SaveStateLocked();
    [[nodiscard]] std::vector<std::filesystem::path> FoldersLocked() const;

    // Takes owner's conversion out, so it can be stopped without m_mutex
    // (its exit callback takes it). The stream's ID and folder, or
    // std::nullopt without a stream.
    std::optional<StreamInfo> DetachConversion(const StreamOwner& owner, std::unique_ptr<Conversion>& conversion);
    // Removes streamId's stream (if still owner's), closing its log.
    void RemoveStream(const StreamOwner& owner, const std::string& streamId);

    Stream* FindLocked(const StreamOwner& owner);
    Stream* FindByIdLocked(const std::string& streamId);

    // A conversion's exit callback, from a backend thread.
    void OnConversionExit(const std::string& streamId, ConversionResult result);
    static void LogConversionExit(const StreamInfo& info, const ConversionResult& result);

    // A Debug line each time the progress crosses another 10%.
    static void LogProgress(Stream& stream, double percent);

    std::mutex m_mutex;
    // By owner key.
    std::map<std::string, Stream> m_streams;

    // One clean-up at a time: the thread's and quit's can overlap.
    std::mutex m_cleanupMutex;
    std::mutex m_cleanupRequestMutex;
    std::condition_variable_any m_cleanupRequested;
    bool m_cleanupWanted = false;
    // Last: stopped and joined before the members it uses go.
    std::jthread m_cleanupThread;
};
