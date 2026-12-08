#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "remote/push/PushState.hpp"
#include "session/SessionBackend.hpp"
#include "session/SessionState.hpp"

namespace mango
{

class SessionCore;

// How often things happen; tests shorten them.
struct SessionTimings
{
    // The change handler is called at most this often.
    std::chrono::milliseconds notifyInterval{100};

    // The selected Chromecast's status.
    std::chrono::milliseconds castPollInterval{2000};

    // Server status, sleep.
    std::chrono::milliseconds housekeepingInterval{1000};

    // Re-reading the library after it changed (a scan changes it per file).
    std::chrono::milliseconds libraryRefreshInterval{500};

    // Between one video's end and the next one's start.
    std::chrono::milliseconds autoplayCountdown{5000};

    // The same notice isn't shown again within this.
    std::chrono::milliseconds noticeRepeatWindow{30000};

    // A TV loaded with a peer's stream straight from the peer that shows
    // no progress within this is reloaded through the relay.
    std::chrono::milliseconds directStallTimeout{15000};
};

// A playback a paired Mango pushed to this one, as Session::PeerPlayback reports it.
// state: "loading", "playing", "paused", "buffering", "idle", "ended" or
// "error".
struct PushedPlayback
{
    std::string receiverId;
    std::string entryId;
    remote::PushState state = remote::PushState::Idle;
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    int audioTrackId = -1;
    int subtitleTrackId = -1;
};

// The app-level state and flows both native apps and the CLI share: the library's sections, the
// devices, starting a stream, the TV's status, cast commands, folder
// autoplay and remembered tracks. Owned by Engine (Engine::GetSession).
//
// Commands return immediately; the work happens on the session's own
// thread. The app learns what changed from the change handler and reads the
// changed parts with Get (the structs in SessionState.hpp; see SessionJson
// for them as JSON).
class Session
{
   public:
    explicit Session(std::unique_ptr<SessionBackend> backend, SessionTimings timings = {});
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Reads settings and the library, finds devices and starts polling.
    // Call after Engine::Start. A second call does nothing.
    void Start();

    // After Start: waits until it has run, so the parts hold the settings
    // and library it read rather than the defaults. False when timeout
    // passed first. Blocks; not from a change handler.
    bool WaitUntilStarted(std::chrono::milliseconds timeout);

    // Stops polling and every worker; commands are ignored afterwards.
    // Waits for a cast command in flight (up to its timeout).
    void Shutdown();

    void SetChangedHandler(SessionChangedHandler handler);

    // One part's latest state: T is one of SessionPartTypes (ServerStatus,
    // LibraryState, ...). Any thread. Every part has a snapshot from
    // construction on.
    template <typename T>
    [[nodiscard]] T Get() const;

    // First start of an app on the session: its own saved last device id
    // and sort order, so nothing is lost. Applied once per installation.
    void ImportAppPreferences(const std::string& lastUsedDeviceId, const std::string& librarySortOrder);

    // Library.
    void AddFile(const std::string& path);
    void AddFolder(const std::string& path);
    void SelectFile();
    void SelectFolder();
    void RescanLibraryFolders();

    // "name" or "dateAdded"; anything else is ignored.
    void SetSortOrder(const std::string& sortOrder);

    // Devices. receiverId as in SessionDevice; "" selects nothing.
    void RefreshDevices();
    void SelectDevice(const std::string& receiverId);

    // The app's own player as a device, played over HLS: kind "airplay" on macOS (name
    // "AirPlay"), "local" on Windows ("This PC") and the Linux desktop app
    // ("This computer"). Its receiverId is the kind. An empty kind takes it
    // away.
    void SetLocalPlayerAvailable(const std::string& kind, const std::string& name);

    // Playback. Play starts fastHash on the selected device, from its resume
    // point unless startSeconds says otherwise. sectionId is the library
    // section it was started from, which becomes the playlist ("" or
    // "manual" for none). Tracks: a kind set in chosen (subtitles -1 for
    // off), else the card's pending pick, else the engine picks. Ignored while another start is
    // running.
    void Play(const std::string& fastHash, const std::string& sectionId,
        std::optional<double> startSeconds = std::nullopt, const TrackRequest& chosen = {});

    // A track picked on a card: kept as a pending pick for Play (the kind
    // that differs from what the card shows), and applied right away when
    // that file is what the TV plays.
    void SelectTracks(const std::string& fastHash, int audioTrackId, int subtitleTrackId);

    // The Now Playing bar: an audio track restarts the stream from 0; a
    // subtitle track switches in place when it can, else reloads where the
    // TV is.
    void SelectAudioTrack(int audioTrackId);
    void SelectSubtitleTrack(int subtitleTrackId);

    // One cast command at a time; a second is ignored, except Seek: the
    // latest seek is sent once the command in flight finishes.
    void PlayPause();
    void Stop();
    void Seek(double positionSeconds);

    // Autoplay's countdown: Cancel stops the chain; PlayNextNow starts the
    // next video at once (also without a countdown, as Next).
    void CancelAutoplay();
    void PlayNextNow();

    // The app's own player (SetLocalPlayerAvailable) reports its position
    // every couple of seconds, and once more with ended when it played to
    // the end.
    void ReportLocalPlayback(double positionSeconds, bool ended);

    // The app's player was closed.
    void LocalPlayerClosed();

    // ---- Pushing from a paired Mango (remote streaming on B)

    // peerId's push: plays entryId (its library, "remote:<peer>:…") on
    // receiverId as this side's own Play would, marked as started by
    // peerId. Refused ("busy") while this side's user, or another peer,
    // plays something. done gets "" once the stream is handed to the
    // device, else the error; on the session thread.
    void PlayForPeer(const std::string& peerId, const std::string& receiverId, const std::string& entryId,
        double startSeconds, const TrackRequest& tracks, std::function<void(const std::string& error)> done);

    // Only while peerId's push is what plays: "play", "pause", "seek"
    // (seconds), "stop"; and its subtitle.
    void ControlForPeer(const std::string& peerId, const std::string& action, double seconds);
    void SetSubtitleForPeer(const std::string& peerId, int subtitleTrackId);

    // peerId's pushed playback, std::nullopt once there's none (this
    // side's user took over). Any thread.
    [[nodiscard]] std::optional<PushedPlayback> PeerPlayback(const std::string& peerId) const;

    // Settings: the engine's setters, which also tell every UI.
    void SetVideoTranscodeMode(const std::string& mode);
    void SetEncodingPreset(const std::string& preset);
    void SetAutoplayNextInFolder(bool enabled);
    void SetListenOnlyWhileStreaming(bool enabled);
    // "One video at a time": applies from the next stream start.
    void SetOneStreamAtATime(bool enabled);
    // "Skip intros and end credits in folders automatically": applies right
    // away, from the next position the player reports.
    void SetSkipIntrosAndCredits(bool enabled);
    // "Share library with TVs (DLNA)": applies right away.
    void SetDlnaServerEnabled(bool enabled);
    // Whether this Mango's own device list has a kind: "chromecast" and
    // "dlna" (searched for, or not at all), "localPlayer" (the app's own
    // player). Off hides that kind's devices now, also from paired Mangos;
    // on searches again. Paired Mangos' devices aren't affected. Unknown
    // kinds are ignored.
    void SetDeviceKindEnabled(const std::string& kind, bool enabled);

    // Debug-level log lines; applies at the next launch.
    void SetLogDebug(bool enabled);

    // Whether the apps send system notifications (see SessionNotice). The
    // engine only keeps the setting.
    void SetShowSystemNotifications(bool enabled);

    // Track preferences (see TrackPreferences). Language codes in any
    // spelling Languages::Normalize takes, best first; unknown ones are
    // dropped. Playback never changes them. Each refreshes the library's
    // pre-selected tracks.
    void SetAudioLanguages(const std::vector<std::string>& codes);
    void SetSubtitleMode(SubtitleMode mode);
    void SetSubtitleLanguages(const std::vector<std::string>& codes);

    // Forgets every folder's remembered track languages.
    void ForgetFolderTracks();

   private:
    std::unique_ptr<SessionCore> m_core;
};

}  // namespace mango
