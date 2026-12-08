#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "pipeline/skip/SkipRange.hpp"

namespace mango
{

// A selectable audio/subtitle track. index is the track's real stream index
// (matches VideoTrack/AudioTrack/SubtitleTrack's own .index in MediaInfo.hpp,
// not its position in this array) — that's what InitiateStream expects
// back for audioTrackId/subtitleTrackId, since FileRecord::find_*_by_index
// looks tracks up by this same index, not by array position.
//
// isExternal marks an audio or subtitle file found next to the video rather
// than a track inside it (index >= 1000, see ExternalAudio and
// ExternalSubtitle); fileName is then that file's name relative to the
// video's folder ("Movie.en.srt", "Rus Sound/LostFilm.mka"), for telling
// two same-language files apart.
struct TrackInfo
{
    int index = 0;
    std::string language;
    std::string title;
    bool isExternal = false;
    std::string fileName;

    bool operator==(const TrackInfo&) const = default;
};

// One folder a library entry was found in — see FolderLocation. folderId
// matches a LibraryFolderEntry's folderId. relativePath is the file's path from
// that folder's root and folderPath the subfolder holding it ("" for the
// root itself), both '/'-separated.
struct LibraryEntryLocation
{
    std::string folderId;
    std::string relativePath;
    std::string folderPath;

    bool operator==(const LibraryEntryLocation&) const = default;
};

// A folder added with Add Folder, for a native UI to build its folder
// sections from (see Engine::GetLibraryFolders). name is the folder's
// own name, for the section header.
struct LibraryFolderEntry
{
    std::string folderId;
    std::string name;
    std::string rootPath;
    std::int64_t addedAtUnixSeconds = 0;

    bool operator==(const LibraryFolderEntry&) const = default;
};

// Snapshot of a library entry for display in a native UI. Deliberately
// mirrors only what a UI needs, not FileRecord's/MediaInfo's full shape.
struct LibraryEntry
{
    std::string fastHash;
    std::string title;
    std::string filePath;
    int videoWidth = 0;
    int videoHeight = 0;
    std::string videoCodec;
    std::vector<TrackInfo> audioTracks;
    std::vector<TrackInfo> subtitleTracks;

    // The tracks Play starts with when the user picks none, so a UI shows
    // them pre-selected — see TrackSelector: the file's last played tracks,
    // its folder's remembered languages, the language preferences, the
    // file's default flags, the first track, in that order. A real stream
    // index (that track's own .index, not its array position), or -1 when
    // the list is empty — and for subtitles also when they'd be off.
    int defaultAudioTrackId = -1;
    int defaultSubtitleTrackId = -1;

    // How far into this file a previous playback session reached — see
    // Engine::ReportPlaybackProgress. 0 if never played, or played for less
    // than PlaybackHistory::minimumResumeSeconds. For showing how much has
    // been watched; Play starts from resumeStartSeconds instead.
    double lastPositionSeconds = 0.0;

    // Where a UI's Play should start: lastPositionSeconds, or 0 once the
    // file is fully watched (isFullyWatched) — resuming a finished movie a
    // second before its end would stop playback instantly.
    double resumeStartSeconds = 0.0;

    // Watched (nearly) all the way through — see PlaybackHistory::
    // completedFraction.
    bool isFullyWatched = false;

    // When playback of this file was last reported, as Unix seconds. 0 if
    // never played.
    std::int64_t lastPlayedAtUnixSeconds = 0;

    // This file's total length, from ffprobe (see MediaInfo::durationSec).
    // Paired with lastPositionSeconds so a UI can show how much of the file
    // has already been watched (lastPositionSeconds / durationSeconds).
    double durationSeconds = 0.0;

    // Absolute local filesystem path to this file's extracted embedded
    // cover/poster image (see CoverExtractor), or empty if it has none. A
    // native UI running on the same machine as the engine can load this
    // directly. Also served as /cover/<streamId> while it streams, for the Chromecast's
    // loading screen (see LoadCastDevice).
    std::string coverPath;

    // True only if this file was added during the server's current run,
    // i.e. it wasn't already in library.json when the server started - see
    // FileRecord::addedThisSession. Lets a UI show a "New" badge that
    // clears itself on the next restart rather than persisting forever.
    bool addedThisSession = false;

    // When this file was first added to the library, as Unix seconds (see
    // FileRecord::addedAtUnixSeconds) — for a UI's "Date Added" sort. 0 if
    // unknown.
    std::int64_t addedAtUnixSeconds = 0;

    // Whether this file was added with Add Movie (UIs list these under
    // "Added Manually"), and every added folder it was found in. A file can
    // be both, and can be in several folders — UIs show it in each place.
    bool addedManually = true;
    std::vector<LibraryEntryLocation> folderLocations;

    // Set for a video in a paired device's library (see
    // RemoteStreaming::GetLibraryEntries): that device's id and name.
    // fastHash is then "remote:<remotePeerId>:<its fastHash there>", and
    // every Engine call taking a fastHash plays it through that device.
    // Such an entry has no filePath and isn't addedManually.
    std::string remotePeerId;
    std::string remotePeerName;

    // For a paired device's video: the names of the folders holding it
    // there — a subfolder's own name, or the added folder's for a file at
    // its root — without their paths. UIs group the device's videos by
    // them (see LibrarySections). Empty for a local video, and for one
    // added manually there or from a device that doesn't send them.
    std::vector<std::string> folderNames;

    // The intro and the end credits this video shares with most episodes
    // of its folder, found once they're fingerprinted (see Engine::
    // GetSkipIntrosAndCredits); unset until then, and when there's none.
    std::optional<SkipRange> intro;
    std::optional<SkipRange> credits;

    bool operator==(const LibraryEntry&) const = default;
};

}  // namespace mango
