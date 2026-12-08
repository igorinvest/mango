#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "pipeline/library/LibrarySections.hpp"
#include "session/ChangeNotifier.hpp"
#include "session/Session.hpp"
#include "session/library/FolderAutoplay.hpp"
#include "session/notices/NoticeList.hpp"
#include "session/playback/DirectFallbackWatch.hpp"
#include "session/playback/PendingTrackPicks.hpp"
#include "session/playback/PlaybackTracker.hpp"
#include "session/playback/SkipPlayback.hpp"
#include "session/playback/SleepActivity.hpp"
#include "session/playback/StreamStarter.hpp"
#include "threading/CastWorker.hpp"
#include "threading/SessionThread.hpp"

namespace mango
{

// Session's implementation. Every member function below Post runs on the
// session thread (Session posts each command); only the constructor,
// Shutdown, Post, SetChangedHandler and Get are called from
// elsewhere. Split over SessionCore.cpp (setup, library, settings,
// devices, publishing) and SessionPlayback.cpp (starting, commands,
// autoplay).
class SessionCore
{
   public:
    SessionCore(std::unique_ptr<SessionBackend> backend, SessionTimings timings);
    ~SessionCore();

    SessionCore(const SessionCore&) = delete;
    SessionCore& operator=(const SessionCore&) = delete;

    void Shutdown();
    void Post(SessionThread::Task task);
    void SetChangedHandler(SessionChangedHandler handler);

    // One part's latest state: T is one of SessionPartTypes.
    template <typename T>
    [[nodiscard]] T Get() const
    {
        return m_snapshots.Get<T>();
    }

    // Setup and housekeeping.
    void Start();
    void ImportAppPreferences(const std::string& lastUsedDeviceId, const std::string& librarySortOrder);

    // Library and settings.
    void AddFile(const std::string& path);
    void AddFolder(const std::string& path);
    void SelectFile();
    void SelectFolder();
    void RescanLibraryFolders();
    void SetSortOrder(const std::string& sortOrder);
    void SetVideoTranscodeMode(const std::string& mode);
    void SetEncodingPreset(const std::string& preset);
    void SetAutoplayNextInFolder(bool enabled);
    void SetListenOnlyWhileStreaming(bool enabled);
    void SetOneStreamAtATime(bool enabled);
    void SetSkipIntrosAndCredits(bool enabled);
    void SetDlnaServerEnabled(bool enabled);
    void SetDeviceKindEnabled(const std::string& kind, bool enabled);
    void SetLogDebug(bool enabled);
    void SetShowSystemNotifications(bool enabled);
    void SetAudioLanguages(const std::vector<std::string>& codes);
    void SetSubtitleMode(SubtitleMode mode);
    void SetSubtitleLanguages(const std::vector<std::string>& codes);
    void ForgetFolderTracks();

    // Devices.
    void RefreshDevices();
    void SelectDevice(const std::string& receiverId);
    void SetLocalPlayerAvailable(const std::string& kind, const std::string& name);

    // Playback (SessionPlayback.cpp).
    void Play(const std::string& fastHash, const std::string& sectionId, std::optional<double> startSeconds,
        const TrackRequest& chosen);
    void SelectTracks(const std::string& fastHash, int audioTrackId, int subtitleTrackId);
    void SelectAudioTrack(int audioTrackId);
    void SelectSubtitleTrack(int subtitleTrackId);
    void PlayPause();
    void Stop();
    void Seek(double positionSeconds);
    void CancelAutoplay();
    void PlayNextNow();
    void ReportLocalPlayback(double positionSeconds, bool ended);
    void LocalPlayerClosed();

    // Pushing from a paired Mango (SessionPush.cpp).
    void PlayForPeer(const std::string& peerId, const std::string& receiverId, const std::string& entryId,
        double startSeconds, const TrackRequest& tracks, std::function<void(const std::string& error)> done);
    void ControlForPeer(const std::string& peerId, const std::string& action, double seconds);
    void SetSubtitleForPeer(const std::string& peerId, int subtitleTrackId);
    // This side's user did something else: a push ends here.
    void TakeOverFromPeer();
    // Any thread.
    [[nodiscard]] std::optional<PushedPlayback> PeerPlayback(const std::string& peerId) const;

   private:
    // What this session last handed to a player.
    struct Playing
    {
        std::string fastHash;
        int audioTrackId = -1;
        int subtitleTrackId = -1;
        std::string target;  // the device's kind, the local player's kind, or "" (no player)
    };

    // A LOAD of a peer's stream straight from the peer, kept to reload it
    // through the relay (see DirectFallbackWatch).
    struct DirectLoad
    {
        ReceiverDevice device;
        StreamRequest request;
        StreamInitiation result;
    };

    // The app's own player: "airplay" (macOS) or "local" (Windows, Linux).
    struct LocalPlayer
    {
        std::string kind;
        std::string name;
    };

    // The stream the app's own player plays.
    struct LocalPlayback
    {
        std::string url;
        double startSeconds = 0.0;
        std::uint64_t playbackId = 0;
        double positionSeconds = 0.0;
        // Open the player full screen (a push from a paired Mango).
        bool fullScreen = false;
        // The player played to the end.
        bool ended = false;
        // A command for the app's player from a paired Mango's push (see
        // NowPlayingState::localCommand); id changes with each.
        std::uint64_t commandId = 0;
        std::string command;
        double commandSeconds = 0.0;
    };

    // What a paired Mango pushed here and still owns (see PlayForPeer).
    struct Push
    {
        std::string peerId;
        std::string receiverId;
        std::string entryId;
        // Until the stream is handed over.
        std::function<void(const std::string& error)> done;
    };

    // Setup and housekeeping (SessionCore.cpp).
    void ScheduleHousekeeping();
    void Housekeeping();
    void RefreshServer();
    void OnTranscodeChanged();
    void RefreshTranscode();
    [[nodiscard]] TranscodeStatus SelectedTranscode();
    void RefreshSleep();
    void OnLibraryChanged();
    void ScheduleLibraryRefresh();
    void RefreshLibrary();
    void RebuildSections();
    void RefreshSettings();
    // After a preference change: settings and the entries' defaults.
    void RefreshPreferences();

    // Devices (SessionCore.cpp).
    void ApplyDevices(const ReceiverDiscovery& result);
    void KeepOrPickSelection();
    void ApplySelection(const std::string& receiverId);
    [[nodiscard]] std::vector<SessionDevice> Receivers() const;
    // The settings' device switches: the scanned kinds to search for, and
    // whether a scanned device's kind is listed.
    [[nodiscard]] std::vector<std::string> SearchedKinds() const;
    [[nodiscard]] bool IsSearched(const std::string& kind) const;
    [[nodiscard]] std::optional<ReceiverDevice> SelectedDevice() const;
    [[nodiscard]] bool IsLocalPlayerSelected() const;
    [[nodiscard]] static bool IsLocalTarget(const std::string& target);
    // The local player's entry in device-profiles.json: "local:windows" or
    // "local:linux"; "" for AirPlay, which uses the HLS defaults.
    [[nodiscard]] std::string LocalDeviceKey() const;

    // Lookups.
    [[nodiscard]] const LibraryEntry* FindEntry(const std::string& fastHash) const;
    [[nodiscard]] std::optional<std::string> NextFastHash(const std::string& fastHash) const;
    [[nodiscard]] std::string NoNextReason() const;

    // Publishing: each part's JSON, and a change mark when it differs.
    void PublishAll();
    void PublishServer();
    void PublishLibrary();
    void PublishTranscode();
    void PublishDevices();
    void PublishNowPlaying();
    void PublishAutoplay();
    void PublishSettings();
    void PublishNotices();

    // Stores state as its part's snapshot; marks the part changed if it is.
    template <typename T>
    void Publish(T state)
    {
        if (m_snapshots.Store(std::move(state)))
        {
            m_notifier.Mark(kSessionPartOf<T>);
        }
    }

    // Notices: added to the list (unless a repeat) and logged.
    void ShowNotice(std::string_view code, NoticeParams params, const std::string& fastHash = "");
    void OnFileReset(const std::string& file, const std::string& backup);
    // Shows ffmpegMissing when the backend found no media tools.
    void CheckMediaTools();
    void OnRemoteNotice(const std::string& code, NoticeParams params);
    // {"title": ...} for a file in the library, else nothing.
    [[nodiscard]] NoticeParams TitleParams(const std::string& fastHash) const;
    [[nodiscard]] std::string SelectedDeviceName() const;
    [[nodiscard]] NowPlayingState BuildNowPlaying() const;
    [[nodiscard]] AutoplayState BuildAutoplay() const;
    [[nodiscard]] std::string PlaybackStateName() const;

    // Pushing from a paired Mango (SessionPush.cpp).
    [[nodiscard]] bool IsBusyFor(const std::string& peerId) const;
    void FinishPush(const std::string& fastHash, const std::string& error);
    void UpdatePushSnapshot();
    [[nodiscard]] remote::PushState PushedState() const;
    void SendLocalCommand(const std::string& action, double seconds);

    // Pushing to a paired Mango's devices (SessionPush.cpp).
    void RefreshPeerDevices();
    void PushToPeer(const ReceiverDevice& device, const LibraryEntry& entry, const TrackRequest& tracks,
        StartIntent intent, std::optional<double> startSeconds);
    void SwitchPeerSubtitle(const ReceiverDevice& device, const LibraryEntry& entry, int subtitleTrackId);
    void OnPushed(const std::string& fastHash, const std::string& error);
    // A device rather than the app's own player: polled for its status.
    [[nodiscard]] static bool IsPolledTarget(const std::string& target);

    // Track picks (SessionPlayback.cpp).
    // What a fresh start of fastHash sends as chosen: chosen's kinds, else
    // the card's pending picks, else nothing (the engine picks).
    [[nodiscard]] TrackRequest ChosenTracks(const std::string& fastHash, const TrackRequest& chosen = {}) const;
    // What entry's card shows: its pending picks over its defaults.
    [[nodiscard]] TrackChoice ShownTracks(const LibraryEntry& entry) const;
    [[nodiscard]] std::vector<TrackChoice> BuildTrackChoices() const;

    // Starting (SessionPlayback.cpp).
    bool StartStream(const LibraryEntry& entry, const TrackRequest& tracks, StartIntent intent,
        std::optional<double> startSeconds = std::nullopt);
    [[nodiscard]] double StartPosition(
        const LibraryEntry& entry, StartIntent intent, std::optional<double> livePosition) const;
    [[nodiscard]] std::optional<double> LivePosition(const std::string& fastHash) const;
    void OnSwitchedInPlace(const StreamRequest& request, const StreamInitiation& result);
    void OnStreamReady(const StreamRequest& request, const StreamInitiation& result);
    void OnStreamFailed(const StreamRequest& request, const std::string& error);
    void NotePlaying(const StreamRequest& request, const StreamInitiation& result, const std::string& target);
    void HandOverLocal(const StreamRequest& request, const StreamInitiation& result);
    void LoadOnTv(const ReceiverDevice& device, const StreamRequest& request, const StreamInitiation& result);
    void OnLoaded(CastCommandResult result);
    void CheckDirectPlayback(const PolledStatus& polled);
    void FallBackToRelay();
    void OnRelayUrl(const DirectLoad& load, double resumeSeconds, const std::optional<std::string>& serverUrl);
    [[nodiscard]] static std::vector<CastSubtitleTrackRef> SubtitleTracks(
        const LibraryEntry& entry, const StreamInitiation& result);

    // Device commands (SessionPlayback.cpp).
    void RunCommand(const ReceiverDevice& device, std::function<CastCommandResult(const ReceiverDevice&)> send);
    void RunSeek(const ReceiverDevice& device, double positionSeconds);
    // "Skip intros and end credits": jumps over the piece positionSeconds
    // is in, once the conversion has reached where it lands.
    void CheckSkip(double positionSeconds);
    [[nodiscard]] std::optional<SkipPlayback::Converted> PlayingConversion(const LibraryEntry& entry) const;
    void OnCommandDone(const ReceiverDevice& device, CastCommandResult result);
    [[nodiscard]] std::string CommandBlocker() const;

    // The TV's status and the end of playback (SessionPlayback.cpp).
    [[nodiscard]] PollContext MakePollContext() const;
    void OnPolledStatus(const PolledStatus& polled);
    void RestoreFromTv(const CastPlaybackStatus& status);
    void OnEndVerdict(PlaybackEndKind endKind, const std::string& fastHash, int token);
    void ShowEndNotice(PlaybackEndKind endKind, const std::string& fastHash);

    // Autoplay (SessionPlayback.cpp).
    void RequestPlaylist(const std::string& fastHash, const std::string& sectionId, bool isAutoplay);
    void ScheduleNext(const std::string& fastHash);
    void OnCountdownFired(const std::string& nextFastHash);
    void CancelCountdown();
    void Autoplay(const std::string& fastHash);
    void HandleStreamStartFailure(const std::string& fastHash, const std::string& error);

    std::unique_ptr<SessionBackend> m_backend;
    const SessionTimings m_timings;

    SessionThread m_thread;
    ChangeNotifier m_notifier;
    SessionSnapshots m_snapshots;

    // Blocking work, each kind on its own thread so a slow TV doesn't hold
    // up a stream start or a status poll.
    CastWorker m_streamWorker{"stream"};
    CastWorker m_commandWorker{"cast command"};
    CastWorker m_statusWorker{"cast status"};
    CastWorker m_discoveryWorker{"discovery"};
    CastWorker m_libraryWorker{"library"};

    PendingTrackPicks m_picks;
    FolderAutoplay m_autoplay;
    StreamStarter m_starter;
    PlaybackTracker m_tracker;
    SleepActivity m_sleep;

    bool m_started = false;
    bool m_stopped = false;
    SessionThread::TimerId m_housekeepingTimer = 0;

    ServerStatus m_server;
    TranscodeStatus m_transcode;
    bool m_preventSleep = false;

    LibraryState m_library;
    std::unordered_map<std::string, std::size_t> m_entryIndex;
    LibrarySections::SortOrder m_sortOrder = LibrarySections::SortOrder::DateAdded;
    std::atomic<bool> m_libraryRefreshPending{false};
    SessionThread::Clock::time_point m_lastLibraryRefresh{};

    SettingsState m_settings;

    // Found by the last scan (Chromecasts).
    std::vector<ReceiverDevice> m_scannedDevices;
    bool m_discovering = false;
    bool m_discoveryFailed = false;
    bool m_discoveredOnce = false;
    std::optional<LocalPlayer> m_localPlayer;
    std::string m_selectedReceiverId;
    std::string m_lastUsedDeviceId;

    Playing m_playing;
    LocalPlayback m_local;
    SkipPlayback m_skips;

    // Pushing from a paired Mango: what it pushed, and the snapshot
    // PeerPlayback reads from any thread.
    std::optional<Push> m_push;
    mutable std::mutex m_pushMutex;
    std::string m_pushSnapshotPeer;
    std::optional<PushedPlayback> m_pushSnapshot;

    // Pushing to a paired Mango's devices: their entries in the device list.
    std::vector<ReceiverDevice> m_peerDevices;
    bool m_loading = false;
    std::optional<DirectLoad> m_directLoad;
    DirectFallbackWatch m_directWatch{m_timings.directStallTimeout};
    bool m_commandInFlight = false;
    std::optional<double> m_pendingSeek;
    SessionThread::TimerId m_countdownTimer = 0;

    NoticeList m_notices;
};

}  // namespace mango
