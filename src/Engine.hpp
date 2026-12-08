#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "chromecast/CastCommandResult.hpp"
#include "chromecast/CastDevice.hpp"
#include "chromecast/ChromecastControl.hpp"
#include "configuration/CallbackRegister.hpp"
#include "configuration/Languages.hpp"
#include "pipeline/TrackRequest.hpp"
#include "pipeline/library/LibraryEntry.hpp"
#include "pipeline/library/LibraryFolder.hpp"
#include "pipeline/playback/PlaybackEnd.hpp"
#include "pipeline/stream/StreamInitiation.hpp"
#include "pipeline/stream/TranscodeStatus.hpp"
#include "pipeline/stream/profiles/PlaylistType.hpp"
#include "pipeline/stream/profiles/SupportedFormats.hpp"
#include "pipeline/stream/target/StreamDevice.hpp"
#include "server/ServerStatus.hpp"

namespace mango
{

class Session;
class RemoteStreaming;

// What an app sets up once, when it creates its Engine. Every field is
// optional: left empty, the engine does what it does without it.
struct EngineOptions
{
    // Where settings, the library and the remote identity and peers are
    // kept (UTF-8). Empty: the platform's default (see
    // File::getApplicationDataPath). Applied before the engine reads
    // anything, so only the first Engine of a process sets it.
    std::string dataFolder = {};

    // The native "pick a video file" dialog. Empty: SelectFile logs a
    // warning and adds nothing.
    CallbackRegister::OpenFileHandler openFile = {};

    // The native "pick a folder" dialog. Empty: SelectFolder logs a warning
    // and adds nothing.
    CallbackRegister::OpenFolderHandler openFolder = {};

    // The native secret store (Keychain, Credential Manager) that keeps this
    // device's remote streaming key. Empty: the key stays in
    // remote/identity.json, readable only by the user. A key already in that
    // file moves into the store.
    CallbackRegister::SecretStoreHandlers secretStore = {};

    // The app's version, for each stream log's header line and the version
    // paired Mangos see. Empty: none.
    std::string appVersion = {};
};

// Public entry point into the Mango engine. This is the only header a
// consuming app (test harness or a native macOS/Windows shell) should need —
// everything else (httplib, glaze, the HTTP routes, the stream pipeline) is
// an internal implementation detail and stays out of this include path.
class Engine
{
   public:
    // Everything in options is in place before the engine uses it. The
    // regular calls below are for after.
    explicit Engine(EngineOptions options = {});
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Makes the engine ready to stream and returns immediately. The HTTP
    // port isn't opened here: each InitiateStream opens it on the
    // current LAN address, and it closes again once playback is over (see
    // ServerStatus). Safe to call once; a second call before Stop() is a
    // no-op.
    void Start();

    // Closes the HTTP port if open and blocks until it has fully shut down. Deliberately
    // leaves any in-flight transcode running — see ShutdownCoordinator for
    // that, which is a separate, intentionally-independent lifecycle.
    void Stop();

    // For the app's quit: closes the links to paired Mangos, local
    // signaling (and its port) and the signaling service's socket, and
    // stops the server, so the others see this Mango leave right away
    // instead of noticing later. Remote commands are ignored afterwards;
    // the library and the session keep working until the engine goes. The
    // destructor does the same: calling both is fine.
    void Shutdown();

    ServerStatus GetStatus() const;

    // Base64-encoded security-scoped bookmarks (macOS) for every file and
    // every added folder currently in the library. Call at startup, before accepting requests,
    // and start accessing each one — NSOpenPanel's grant from whichever
    // launch a file was added in doesn't survive a restart.
    std::vector<std::string> GetSecurityBookmarks() const;

    // Evicts library entries whose file is genuinely gone, then queues a
    // background re-scan of every added folder (see RescanLibraryFolders).
    // Call once, after every bookmark from GetSecurityBookmarks() has been
    // resolved *and* had -startAccessingSecurityScopedResource called on
    // it — calling it any earlier would mistake "sandboxed, not accessible
    // yet" for "deleted" and evict (and lose the bookmark for) every
    // library entry.
    void PruneMissingLibraryFiles();

    // Opens the native "select a video file" dialog (via the registered
    // OpenFileHandler) and adds the chosen file to the library. Returns
    // immediately; the add itself completes asynchronously once the user
    // picks a file.
    void SelectFile();

    // Opens the native "select a folder" dialog (via the registered
    // OpenFolderHandler) and adds the chosen folder to the library, then
    // scans it on a background thread: every supported video anywhere
    // under it is added. Returns immediately. Picking a folder that's
    // already added (or inside one) just re-scans it; added folders inside
    // the chosen one are merged into it. Progress: see
    // GetLibraryScanStatus.
    void SelectFolder();

    // Adds the video at filePath (UTF-8) to the library, no dialog: probes
    // it, extracts its cover and persists the library before returning.
    // Returns false if it's unreadable or not a playable video. No
    // security-scoped bookmark — for clients without a picker (the CLI).
    bool AddFile(const std::string& filePath);

    // Adds the folder at folderPath (UTF-8) like SelectFolder does, no
    // dialog. Returns immediately; the scan runs in the background.
    void AddFolder(const std::string& folderPath);

    // Queues a background re-scan of every added folder — picks up new
    // videos, follows moved ones and drops deleted ones. Unchanged files
    // (same size and modification time) aren't re-read. For a UI's Refresh.
    void RescanLibraryFolders();

    // Current contents of the library.
    [[nodiscard]] std::vector<LibraryEntry> GetLibraryEntries() const;

    // Every folder added with SelectFolder or AddFolder. UIs build their
    // folder sections from this plus each LibraryEntry's folderLocations.
    [[nodiscard]] std::vector<LibraryFolderEntry> GetLibraryFolders() const;

    // What the folder scanner is doing right now. filesTotal is 0 while the
    // folder is still being walked. For a UI's "Scanning Movies… 34/120".
    [[nodiscard]] LibraryScanStatus GetLibraryScanStatus() const;

    // Scans the local network for Chromecast receivers (mDNS). Blocks the
    // calling thread for up to timeoutMs — call this off the main/UI thread.
    [[nodiscard]] CastDiscoveryResult DiscoverCastDevices(int timeoutMs = 3000) const;

    // Connects directly to a Chromecast (found via DiscoverCastDevices) and
    // asks what it's currently playing. Blocks the calling thread for up to
    // timeoutMs — call this off the main/UI thread.
    [[nodiscard]] CastPlaybackStatus QueryCastPlaybackStatus(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;

    // Sends a playback command to a Chromecast over its CastV2 control
    // channel — works regardless of which process (this one or another
    // server on the network) started the cast, unlike track selection.
    // Every command first resolves the receiver's active media session, so
    // it only does anything while some media is actually loaded: Success,
    // SentUnconfirmed, NoActiveMedia or Unreachable. Blocks the calling
    // thread for up to timeoutMs — call these off the main/UI thread.
    [[nodiscard]] CastCommandResult PlayCastDevice(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;
    [[nodiscard]] CastCommandResult PauseCastDevice(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;

    // Stops the current media session (equivalent to a media-level "stop",
    // not closing the receiver app itself).
    [[nodiscard]] CastCommandResult StopCastDevice(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;

    // Also ends a pending resume (see LoadCastDevice) — after the user
    // seeks, wherever playback is reported next is real.
    [[nodiscard]] CastCommandResult SeekCastDevice(
        const std::string& ipAddress, int port, double positionSeconds, int timeoutMs = 3000) const;

    // Starts playing contentUrl fresh on a Chromecast, launching its Default
    // Media Receiver if nothing's running (or reusing it if it already is).
    // Unlike Play/Pause/Stop/Seek, doesn't require anything to already be
    // loaded — this is what gets a stream (e.g. from InitiateStream)
    // onto the TV in the first place. contentType is a MIME type (e.g.
    // "application/dash+xml" for the DASH manifests this server produces);
    // title is shown on the receiver's now-playing screen. fastHash
    // identifies which library file this is (see InitiateStream) —
    // used only to check which of subtitleTracks' candidates actually
    // have an extracted file yet, and to send its cover (when it has one) as
    // the poster the receiver shows while loading; not sent to the device
    // itself.
    // subtitleTracks is every subtitle track the file has. Every text track
    // among them is declared to the receiver,
    // extracted or not, so SetCastSubtitleTrack can later switch to any of
    // them in place. The Default Media Receiver eagerly fetches every
    // declared track's contentUrl at LOAD time, and a single 404 among them
    // turns subtitles off entirely — so the server holds a request for a
    // track still being extracted until its .vtt exists, and bitmap tracks
    // (which never get one) aren't declared at all.
    // activeSubtitleTrackIndex (-1 for none) picks which declared track
    // starts active. startTimeSeconds resumes playback there instead of
    // from the beginning — LibraryEntry::resumeStartSeconds for a fresh
    // Play, or the receiver's current position when reloading for a
    // subtitle change that couldn't switch in place. Until the receiver
    // actually reaches startTimeSeconds, ReportPlaybackProgress ignores
    // reports from well before it (see PlaybackHistory::BeginSession), so
    // the ~0 a receiver can report while it buffers doesn't overwrite the
    // remembered position. Returns Success, SentUnconfirmed or
    // Unreachable. A cold app launch can
    // take a few seconds, hence the longer default timeout than the other
    // cast commands. Blocks the calling thread for up to timeoutMs — call
    // this off the main/UI thread.
    [[nodiscard]] CastCommandResult LoadCastDevice(const std::string& ipAddress, int port,
        const std::string& contentUrl, const std::string& contentType, const std::string& title,
        const std::string& fastHash, std::vector<CastSubtitleTrackRef> subtitleTracks,
        int activeSubtitleTrackIndex, double startTimeSeconds = 0.0, int timeoutMs = 6000) const;

    // Switches which subtitle track (if any) is showing on an already-
    // casting session without restarting playback — see ChromecastControl::
    // SetActiveSubtitleTrack. subtitleTrackIndex must have been declared in
    // that session's LoadCastDevice call (pass -1 to turn subtitles off) —
    // i.e. be a text track of fastHash's file. If it isn't, this returns
    // TrackNotAvailable without contacting the device at all. Callers
    // should fall back to InitiateStream + LoadCastDevice in that case.
    // Blocks the calling thread for up to timeoutMs — call this off the
    // main/UI thread.
    [[nodiscard]] CastCommandResult SetCastSubtitleTrack(const std::string& ipAddress, int port,
        const std::string& fastHash, int subtitleTrackIndex, int timeoutMs = 3000) const;

    // Starts (or reuses an already-running) transcode/stream for a library
    // file, in-process since this server owns the pipeline directly.
    // tracks holds the tracks the user chose, as indices from the matching
    // LibraryEntry's audioTracks/subtitleTracks (see TrackInfo) — subtitle
    // -1 for no subtitles. A kind left std::nullopt is picked by the engine
    // (see TrackSelector), and only a chosen kind is remembered for the
    // file's folder. The result says which tracks play. Changing the audio track,
    // or switching playlist, from what's currently running restarts the whole
    // pipeline; a subtitle-only change is cheaper. playlist picks the stream
    // kind: DASH (the default, for Chromecast) or HLS (for local
    // AVPlayer/AirPlay playback). deviceKey ("chromecast:<id>", see
    // CastDevice::castId) applies that TV's settings from device-profiles.json;
    // empty uses the defaults. device is where it plays, for the stream's
    // folder under the logs folder (see StreamFolders); the default is
    // "Other".
    [[nodiscard]] StreamInitiation InitiateStream(const std::string& fastHash, const TrackRequest& tracks,
        PlaylistType playlist = PlaylistType::DASH, const std::string& deviceKey = {},
        const StreamDevice& device = {}) const;

    // A TV (deviceKey as for InitiateStream) couldn't play the paired
    // peer's video fastHash from the peer's own address (path "direct"):
    // the serverUrl of this server's relay to load it from instead, "" when
    // there is none. That peer and TV use the relay for the rest of this
    // run. The peer's stream keeps running. Blocking (opens the server).
    [[nodiscard]] std::string FallBackToRelay(const std::string& fastHash, const std::string& deviceKey) const;

    // Every language the engine knows, sorted by name — for the language
    // preference pickers (see Session::SetAudioLanguages).
    [[nodiscard]] std::vector<LanguageListItem> GetLanguages() const;

    // Current global video-transcode-mode setting — one of "automatic"
    // (capability-based copy-vs-decode decision, the default), "forceCopy",
    // or "forceDecode" (see VideoTranscodeModeSetting). Applies to every
    // subsequent InitiateStream call server-wide — it's a standing
    // preference, not a per-stream parameter.
    [[nodiscard]] std::string GetVideoTranscodeMode() const;

    // Sets the global video-transcode-mode setting — same three values as
    // GetVideoTranscodeMode(). An unrecognized value leaves the setting
    // unchanged.
    void SetVideoTranscodeMode(const std::string& mode);

    // Current global target quality for converted video - "720p", "1080p"
    // (the default) or "4k" (see EncodingPresetSetting). Caps the output
    // size (and what Automatic mode copies) and picks the bitrates, for
    // every subsequent InitiateStream call.
    [[nodiscard]] std::string GetEncodingPreset() const;

    // Sets the target quality - same three values as GetEncodingPreset().
    // An unrecognized value leaves the setting unchanged.
    void SetEncodingPreset(const std::string& preset);

    // What the Supported Formats window shows for playlist's profile -
    // Chromecast (DASH) or AirPlay (HLS). See SupportedFormatsInfo.
    // conversion lists what this machine converts video to, best first,
    // and is empty when it can't; it waits for the encoder probe.
    [[nodiscard]] SupportedFormatsInfo GetSupportedFormats(PlaylistType playlist) const;

    // The media tools the engine found (one line per ffmpeg install), for
    // the console's startup report. Waits for the background probe's
    // install stage, which Start begins.
    [[nodiscard]] std::vector<std::string> GetMediaTools() const;

    // Each of these writes stream-profiles.json straight away; the change
    // applies to the next stream that starts. Codecs outside the window's
    // list (SupportedFormats::kVideoCodecs/kAudioCodecs) are ignored.
    //
    // maxResolution "720p"/"1080p"/"4k" replaces the codec's entries with
    // its built-in ones for that size; std::nullopt (Not supported) removes
    // them. An unrecognized value is ignored.
    void SetVideoCodecMaxResolution(
        PlaylistType playlist, const std::string& codec, const std::optional<std::string>& maxResolution);
    void SetAudioCodecSupported(PlaylistType playlist, const std::string& codec, bool supported);
    void SetRotationSupported(PlaylistType playlist, bool supported);
    void RestoreSupportedFormatDefaults(PlaylistType playlist);

    // How long a native app should wait after InitiateStream succeeds
    // before handing the stream to a player (the AirPlay sheet, or
    // LoadCastDevice), in milliseconds — so ffmpeg has the first segments
    // ready when they're requested. From settings.json's
    // "streamStartDelayMs" (default 3000, clamped to 0-30000); see
    // StreamStartDelaySetting.
    [[nodiscard]] int GetStreamStartDelayMs() const;

    // Whether the current stream's conversion has reached settings.json's
    // "streamStartReadyPercent" (default 10) — native apps poll this during
    // the GetStreamStartDelayMs wait and hand the stream over as soon as it
    // turns true, instead of always waiting the full delay. For a paired
    // peer's video, the peer's conversion as it reports it.
    [[nodiscard]] bool IsStreamStartReady() const;

    // Records how far into fastHash's playback a client actually reached,
    // plus which audio/subtitle track were active (subtitleTrackId -1 for
    // "off") — meant to be called periodically (e.g. every playback-status
    // poll tick) while something plays, from whichever client is driving
    // it (Chromecast control or a local AirPlay player). The next
    // GetLibraryEntries call reflects this via LibraryEntry's
    // lastPositionSeconds/resumeStartSeconds/isFullyWatched/
    // defaultAudioTrackId/defaultSubtitleTrackId, so a later
    // InitiateStream + LoadCastDevice/local player can resume from the
    // same spot with the same tracks. Every rule about what's remembered
    // lives in PlaybackHistory::Report. No-op if fastHash isn't in the
    // library.
    void ReportPlaybackProgress(
        const std::string& fastHash, double positionSeconds, int audioTrackId, int subtitleTrackId);

    // How much of the currently-initiated stream's source file ffmpeg has
    // fully transcoded, as a percentage (0-100) — see StreamManager::
    // GetTranscodeProgressPercent. Distinct from lastPositionSeconds/
    // ReportPlaybackProgress, which track how far a client has watched, not
    // how far the transcode itself has gotten. Returns -1 if nothing is
    // currently streaming (either never started, or stopped since). For a
    // paired peer's video, the peer's conversion (see GetTranscodeStatus).
    [[nodiscard]] double GetTranscodeProgressPercent() const;

    // GetTranscodeProgressPercent plus the fastHash it belongs to — lets a
    // UI attribute progress to the
    // right movie even for a stream it didn't start itself (one restored
    // after a restart, or started by another app). For a paired peer's
    // video, fastHash is its "remote:..." id and the status is what the peer
    // last reported over the link — nothing while that link is down.
    [[nodiscard]] TranscodeStatus GetTranscodeStatus() const;

    // Seconds since the HTTP server last served a stream file to any client
    // — see StreamActivity. A playing client keeps requesting segments, so
    // native apps treat a recent request as "something is playing" (to keep
    // the machine awake), however that playback was started. -1 if nothing
    // has been served since launch.
    [[nodiscard]] double GetSecondsSinceLastStreamRequest() const;

    // Whether fastHash's playback on a Chromecast finished (watched to the
    // end) or stopped any other way, for Play-next-in-folder. status is a
    // QueryCastPlaybackStatus result. Unknown: unreachable, or nothing to go
    // on. Finished needs the receiver's end (IDLE/FINISHED, or the session
    // gone) *and* the last ReportPlaybackProgress position within
    // max(60 s, 3%) of the ffprobe duration — so a conversion that died
    // halfway, which a receiver also plays "to the end", is Stopped. A Stop
    // sent through NotifyPlaybackStoppedByUser makes it Stopped too. Doesn't
    // contact the device; the same status keeps giving the same answer, so
    // callers act on the first Finished only.
    [[nodiscard]] PlaybackEndKind ClassifyCastPlaybackEnd(
        const std::string& fastHash, const CastPlaybackStatus& status) const;

    // The same, for a player the engine can't see (AirPlay's AVPlayer).
    // endReason is "Ended", "Stopped" or "Error"; positionSeconds is where
    // the player was when it ended.
    [[nodiscard]] PlaybackEndKind ClassifyLocalPlaybackEnd(
        const std::string& fastHash, double positionSeconds, const std::string& endReason) const;

    // Call from the app's Stop: whatever the player says next about
    // fastHash is "Stopped", never "Finished", until fastHash is started
    // again (InitiateStream).
    void NotifyPlaybackStoppedByUser(const std::string& fastHash);

    // "Play next video in folder automatically" — see AutoplaySetting.
    // Default true.
    [[nodiscard]] bool GetAutoplayNextInFolder() const;
    void SetAutoplayNextInFolder(bool enabled);

    // "Listen only while streaming" (default true; see ListenModeSetting):
    // the HTTP port opens with a stream and closes after playback. Off
    // keeps it open while the engine runs. Applies right away: turning it
    // off listens now; turning it on closes the port once nothing is being
    // fetched.
    [[nodiscard]] bool GetListenOnlyWhileStreaming() const;
    void SetListenOnlyWhileStreaming(bool enabled);

    // "One video at a time" (default false; see OneStreamSetting): every
    // stream start stops every other stream - a paired Mango's, a TV
    // browsing Mango - and deletes its converted files. Applies from the
    // next stream start.
    [[nodiscard]] bool GetOneStreamAtATime() const;
    void SetOneStreamAtATime(bool enabled);

    // "Skip intros and end credits in folders automatically" (default
    // false; see SkipSetting): converted episodes of a folder are
    // fingerprinted at the lowest priority, and the intro and credits most
    // of them share are skipped while they play. Applies right away.
    [[nodiscard]] bool GetSkipIntrosAndCredits() const;
    void SetSkipIntrosAndCredits(bool enabled);

    // "Share library with TVs (DLNA)" (default false; see DlnaServerSetting):
    // Mango as a DLNA media server that TVs browse (see
    // dlna/server/DlnaMediaServer.hpp). Applies right away; while on, the
    // HTTP port stays open.
    [[nodiscard]] bool GetDlnaServerEnabled() const;
    void SetDlnaServerEnabled(bool enabled);

    // Writes one line into the engine's log, so the app's decisions and the
    // engine's share one timeline. level is
    // "Error", "Warning", "Info" or "Debug" (unknown: Info); category is one
    // of the app's: "App", "Playlist", "UI". While a stream is current the
    // line lands in its folder's mango.log, next to ffmpeg.log. Never blocks
    // on I/O; a disabled Debug line costs only the call.
    void Log(const std::string& level, const std::string& category, const std::string& message);

    // Where settings.json and the hand-edited files (device-profiles.json,
    // encoding-defaults.json, stream-profiles.json) are: the app data
    // folder. UTF-8.
    [[nodiscard]] std::string GetSettingsFolder() const;

    // The stream folders, each with its mango.log and ffmpeg.log. UTF-8;
    // the folder may not exist before the first stream.
    [[nodiscard]] std::string GetLogsFolder() const;

    // The app-level state and flows the apps share — stream start, the
    // TV's status, cast commands, autoplay, live change notifications (see
    // session/Session.hpp). Started by Start(); lives as long as the
    // engine.
    [[nodiscard]] Session& GetSession();

    // Remote streaming between two Mango apps: pairing and the encrypted
    // link to each paired device (see remote/RemoteStreaming.hpp). Started
    // by Start(); lives as long as the engine.
    [[nodiscard]] RemoteStreaming& GetRemote();
    [[nodiscard]] const RemoteStreaming& GetRemote() const;

   private:
    [[nodiscard]] PlaybackEndKind Classify(const std::string& fastHash, const PlayerEnd& end) const;

    struct Impl;
    std::unique_ptr<Impl> impl;

    // Applies what must be in place before Impl's members are built.
    static std::unique_ptr<Impl> MakeImpl(const EngineOptions& options);
    void ApplyAppVersion(const std::string& version);
};

}  // namespace mango
