#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "chromecast/CastCommandResult.hpp"
#include "chromecast/CastDevice.hpp"
#include "common/ErrorCode.hpp"
#include "configuration/TrackPreferences.hpp"
#include "pipeline/TrackRequest.hpp"
#include "pipeline/library/LibraryEntry.hpp"
#include "pipeline/playback/PlaybackEnd.hpp"
#include "pipeline/stream/StreamInitiation.hpp"
#include "pipeline/stream/TranscodeStatus.hpp"
#include "pipeline/stream/profiles/PlaylistType.hpp"
#include "pipeline/stream/target/StreamDevice.hpp"
#include "receivers/ReceiverDevice.hpp"
#include "server/ServerStatus.hpp"
#include "session/SessionState.hpp"

namespace mango
{

// Everything Session needs from the engine, so the session's flows can be
// tested without a real library, network or ffmpeg. EngineSessionBackend is
// the real one. Calls marked blocking are only made off the session thread
// (on a CastWorker).
class SessionBackend
{
   public:
    virtual ~SessionBackend() = default;

    // Server and library.
    virtual ServerStatus GetStatus() = 0;
    virtual std::vector<LibraryEntry> GetLibraryEntries() = 0;
    virtual std::vector<LibraryFolderEntry> GetLibraryFolders() = 0;
    virtual LibraryScanInfo GetScanStatus() = 0;
    virtual TranscodeStatus GetTranscodeStatus() = 0;
    // The conversion of the stream a paired Mango runs on this computer for
    // device, one of that Mango's devices (ReceiverStart::AskPeer).
    virtual TranscodeStatus GetPeerTranscodeStatus(const ReceiverDevice& device) = 0;
    virtual double SecondsSinceLastStreamRequest() = 0;
    virtual void SelectFile() = 0;
    virtual void SelectFolder() = 0;
    virtual bool AddFile(const std::string& path) = 0;  // blocking
    virtual void AddFolder(const std::string& path) = 0;
    virtual void RescanLibraryFolders() = 0;

    // Settings. librarySortOrder and the last used device are session
    // settings, read and written by key.
    virtual SettingsState ReadSettings() = 0;
    virtual std::optional<std::string> ReadSessionSetting(const std::string& key) = 0;
    virtual void WriteSessionSetting(const std::string& key, const std::string& value) = 0;
    virtual void SetVideoTranscodeMode(const std::string& mode) = 0;
    virtual void SetEncodingPreset(const std::string& preset) = 0;
    virtual void SetAutoplayNextInFolder(bool enabled) = 0;
    virtual void SetListenOnlyWhileStreaming(bool enabled) = 0;
    virtual void SetOneStreamAtATime(bool enabled) = 0;
    virtual void SetSkipIntrosAndCredits(bool enabled) = 0;
    virtual void SetDlnaServerEnabled(bool enabled) = 0;
    // kind as in Session::SetDeviceKindEnabled, already checked.
    virtual void SetDeviceKindEnabled(const std::string& kind, bool enabled) = 0;
    virtual void SetLogDebug(bool enabled) = 0;
    virtual void SetShowSystemNotifications(bool enabled) = 0;
    virtual void SetAudioLanguages(const std::vector<std::string>& codes) = 0;
    virtual void SetSubtitleMode(SubtitleMode mode) = 0;
    virtual void SetSubtitleLanguages(const std::vector<std::string>& codes) = 0;
    virtual void ForgetFolderTracks() = 0;

    // Called on any thread, possibly with the library's lock held: must
    // only note the change. Pass empty functions to stop.
    virtual void SetChangeListeners(std::function<void()> onLibrary, std::function<void()> onSettings) = 0;

    // Called on any thread for each hand-edited settings file that couldn't
    // be read and was reset (file and backup are file names), also for those
    // reset before it was set. Must only note it. Pass an empty function to
    // stop.
    using FileResetListener = std::function<void(const std::string& file, const std::string& backup)>;
    virtual void SetFileResetListener(FileResetListener listener) = 0;

    // Called on any thread with each remote streaming notice: its catalog
    // code (see NoticeCode in Notices.hpp) and params. Must only note it.
    // Pass an empty function to stop.
    using RemoteNoticeListener = std::function<void(const std::string& code, const NoticeParams& params)>;
    virtual void SetRemoteNoticeListener(RemoteNoticeListener listener) = 0;

    // Called on any thread each time the progress of a conversion the
    // session shows may have changed: one on this computer, or the app's
    // stream converting on a paired Mango. Must only note it. Pass an empty
    // function to stop.
    virtual void SetTranscodeListener(std::function<void()> listener) = 0;

    // True when no media tool (ffmpeg) was found, so nothing can be probed
    // or converted. Blocking: waits for the media backend's install stage.
    virtual bool MediaToolsMissing() { return false; }

    // Streams.
    // tracks, deviceKey and device as in Engine::InitiateStream.
    virtual StreamInitiation InitiateStream(const std::string& fastHash, const TrackRequest& tracks, PlaylistType playlist,
        const std::string& deviceKey, const StreamDevice& device) = 0;  // blocking
    virtual int StreamStartDelayMs() = 0;
    virtual bool IsStreamStartReady() = 0;
    virtual void ReportPlaybackProgress(
        const std::string& fastHash, double positionSeconds, int audioTrackId, int subtitleTrackId) = 0;
    virtual PlaybackEndKind ClassifyCastEnd(const std::string& fastHash, const CastPlaybackStatus& status) = 0;
    virtual PlaybackEndKind ClassifyLocalEnd(
        const std::string& fastHash, double positionSeconds, const std::string& endReason) = 0;
    virtual void NotifyStoppedByUser(const std::string& fastHash) = 0;

    // A TV with deviceKey couldn't play the paired peer's video fastHash
    // straight from the peer: the serverUrl of this server's relay for it,
    // std::nullopt when there's none. The pair goes through the relay from
    // now on (see Engine::FallBackToRelay). Blocking.
    virtual std::optional<std::string> FallBackToRelay(const std::string& fastHash, const std::string& deviceKey)
    {
        (void)fastHash;
        (void)deviceKey;
        return std::nullopt;
    }

    // Devices, through the receiver of each one's kind (see
    // src/receivers/Receiver.hpp). Command results as Receiver's.

    // Scanned devices of these kinds ("chromecast", "dlna"). Blocking.
    virtual ReceiverDiscovery DiscoverDevices(const std::vector<std::string>& kinds) = 0;

    // A paired Mango's devices. Not blocking: the latest list.
    virtual std::vector<ReceiverDevice> PeerTargetDevices() { return {}; }

    // Blocking.
    virtual CastPlaybackStatus QueryStatus(const ReceiverDevice& device) = 0;
    virtual CastCommandResult Play(const ReceiverDevice& device) = 0;
    virtual CastCommandResult Pause(const ReceiverDevice& device) = 0;
    virtual CastCommandResult Stop(const ReceiverDevice& device) = 0;
    virtual CastCommandResult Seek(const ReceiverDevice& device, double positionSeconds) = 0;
    virtual CastCommandResult SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) = 0;

    // ReceiverStart::LoadUrl devices. Blocking.
    virtual CastCommandResult Load(const ReceiverDevice& device, const ReceiverLoadRequest& request) = 0;

    // ReceiverStart::AskPeer devices: "" once it plays, else the error
    // ("busy", "notAllowed", "targetGone", "unavailable", "peerOffline", a
    // stream error). Blocking.
    virtual std::string AskToPlay(
        const ReceiverDevice& device, const std::string& fastHash, double startSeconds, const TrackRequest& tracks)
    {
        (void)device;
        (void)fastHash;
        (void)startSeconds;
        (void)tracks;
        return ErrorCode::Unavailable;
    }
};

}  // namespace mango
