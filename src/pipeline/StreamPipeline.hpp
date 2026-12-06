#pragma once

#include <expected>
#include <optional>
#include <string>

#include "../media/MediaJob.hpp"
#include "stream/target/StreamDevice.hpp"
#include "stream/StreamManager.hpp"
#include "stream/target/StreamOwner.hpp"
#include "stream/target/StreamTarget.hpp"
#include "library/FileRecord.hpp"
#include "TrackRequest.hpp"
#include "MediaInfo.hpp"

struct StreamInitiationResult
{
    // The stream's random ID (see StreamId) — the first segment of both
    // addresses, and of every subtitle track's ("<streamId>/<index>.vtt").
    std::string streamId;
    std::string streamAddress;
    std::optional<std::string> subtitleAddress;

    // True when this call launched a fresh ffmpeg conversion, false when it
    // reused the one already running (or already finished) for the same
    // file, tracks and target — a reused stream has segments ready to play.
    bool startedNewTranscode = false;

    // The tracks the stream plays, chosen or picked by TrackSelector: -1
    // for none (subtitles off).
    int audioTrackId = -1;
    int subtitleTrackId = -1;
};

class StreamPipeline
{
   public:
    // target is resolved once by the caller (see StreamTargets::Resolve);
    // every step of the start uses that copy. The error says why no stream
    // could be started.
    // request holds the tracks the user chose; TrackSelector picks the
    // others. The stream
    // replaces only owner's own (see StreamOwner); device is where it
    // plays, for its folder (see StreamFolders).
    static std::expected<StreamInitiationResult, ConversionError> InitiateStream(const StreamOwner& owner,
        const std::string& libraryId, const TrackRequest& request, const StreamTarget& target,
        const StreamDevice& device);

   private:
    struct StreamStart
    {
        std::string streamId;
        std::string streamAddress;
        bool startedNewTranscode = false;
    };

    [[nodiscard]] static TrackList SelectTracks(const FileRecord& fileRecord, const TrackRequest& request);

    // The track audioTrackId names — except an external audio file that's
    // no longer on disk, which falls back to a built-in track.
    [[nodiscard]] static std::optional<AudioTrack> SelectAudio(
        const FileRecord& fileRecord, std::optional<int> audioTrackId);

    // Writes the folder memory (see FolderTrackMemory::RememberChosen) for
    // the kinds the user chose in request, and only those: a track the
    // engine picked itself writes nothing. Local and remote streams alike.
    static void RememberFolderChoice(
        const FileRecord& fileRecord, const TrackRequest& request, const TrackList& trackList);

    // Whether owner's running (or finished) conversion already is what
    // this request asks for: same file, audio and video tracks, and target.
    [[nodiscard]] static bool CanReuse(const std::optional<StreamInfo>& current, const FileRecord& fileRecord,
        const TrackList& trackList, const StreamTarget& target);

    // ReuseOrStart, after stopping every other owner's stream when "one
    // video at a time" is on. Then stops streams unused for a week and has
    // the stopped streams' files deleted in the background (see
    // StreamManager::CleanUpFoldersLater).
    [[nodiscard]] static std::expected<StreamStart, ConversionError> StartOrReuse(const StreamOwner& owner,
        const FileRecord& fileRecord, const TrackList& trackList, const StreamTarget& target,
        const StreamDevice& device);

    // Reuses owner's stream when it matches, otherwise stops it and starts
    // a new one in device's folder.
    [[nodiscard]] static std::expected<StreamStart, ConversionError> ReuseOrStart(const StreamOwner& owner,
        const FileRecord& fileRecord, const TrackList& trackList, const StreamTarget& target,
        const StreamDevice& device);

    // Gets the file's WebVTT sidecars into streamFolder (see
    // SubtitleExtractor) and returns the picked track's address, or
    // std::nullopt when none was picked or it couldn't be extracted (e.g. a
    // bitmap PGS track).
    static std::optional<std::string> PrepareSidecarSubtitles(const FileRecord& fileRecord,
        const std::string& streamId, const std::filesystem::path& streamFolder,
        const std::optional<SubtitleTrack>& subtitleTrack);

    // The reused or started stream: its ID and entry file's address.
    [[nodiscard]] static StreamStart StreamStartOf(
        const std::string& streamId, const StreamProfile& profile, bool startedNewTranscode);
};
