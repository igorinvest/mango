#pragma once

#include "receivers/ReceiverRegistry.hpp"
#include "session/SessionBackend.hpp"
#include "session/backend/EngineCastCommands.hpp"

namespace mango
{

class Engine;

// The real SessionBackend: Engine's own methods, plus the change listeners
// of Library, PlaybackHistory and Settings. Device calls go to the receiver
// of the device's kind.
class EngineSessionBackend final : public SessionBackend
{
   public:
    explicit EngineSessionBackend(Engine& engine);
    ~EngineSessionBackend() override;

    ServerStatus GetStatus() override;
    std::vector<LibraryEntry> GetLibraryEntries() override;
    std::vector<LibraryFolderEntry> GetLibraryFolders() override;
    LibraryScanInfo GetScanStatus() override;
    TranscodeStatus GetTranscodeStatus() override;
    TranscodeStatus GetPeerTranscodeStatus(const ReceiverDevice& device) override;
    double SecondsSinceLastStreamRequest() override;
    void SelectFile() override;
    void SelectFolder() override;
    bool AddFile(const std::string& path) override;
    void AddFolder(const std::string& path) override;
    void RescanLibraryFolders() override;

    SettingsState ReadSettings() override;
    std::optional<std::string> ReadSessionSetting(const std::string& key) override;
    void WriteSessionSetting(const std::string& key, const std::string& value) override;
    void SetVideoTranscodeMode(const std::string& mode) override;
    void SetEncodingPreset(const std::string& preset) override;
    void SetAutoplayNextInFolder(bool enabled) override;
    void SetListenOnlyWhileStreaming(bool enabled) override;
    void SetOneStreamAtATime(bool enabled) override;
    void SetSkipIntrosAndCredits(bool enabled) override;
    void SetDlnaServerEnabled(bool enabled) override;
    void SetDeviceKindEnabled(const std::string& kind, bool enabled) override;
    void SetLogDebug(bool enabled) override;
    void SetShowSystemNotifications(bool enabled) override;
    void SetAudioLanguages(const std::vector<std::string>& codes) override;
    void SetSubtitleMode(SubtitleMode mode) override;
    void SetSubtitleLanguages(const std::vector<std::string>& codes) override;
    void ForgetFolderTracks() override;
    void SetChangeListeners(std::function<void()> onLibrary, std::function<void()> onSettings) override;
    void SetFileResetListener(FileResetListener listener) override;
    void SetRemoteNoticeListener(RemoteNoticeListener listener) override;
    void SetTranscodeListener(std::function<void()> listener) override;
    bool MediaToolsMissing() override;

    StreamInitiation InitiateStream(const std::string& fastHash, const TrackRequest& tracks, PlaylistType playlist,
        const std::string& deviceKey, const StreamDevice& device) override;
    int StreamStartDelayMs() override;
    bool IsStreamStartReady() override;
    void ReportPlaybackProgress(
        const std::string& fastHash, double positionSeconds, int audioTrackId, int subtitleTrackId) override;
    PlaybackEndKind ClassifyCastEnd(const std::string& fastHash, const CastPlaybackStatus& status) override;
    PlaybackEndKind ClassifyLocalEnd(
        const std::string& fastHash, double positionSeconds, const std::string& endReason) override;
    void NotifyStoppedByUser(const std::string& fastHash) override;
    std::optional<std::string> FallBackToRelay(const std::string& fastHash, const std::string& deviceKey) override;

    ReceiverDiscovery DiscoverDevices(const std::vector<std::string>& kinds) override;
    std::vector<ReceiverDevice> PeerTargetDevices() override;
    CastPlaybackStatus QueryStatus(const ReceiverDevice& device) override;
    CastCommandResult Play(const ReceiverDevice& device) override;
    CastCommandResult Pause(const ReceiverDevice& device) override;
    CastCommandResult Stop(const ReceiverDevice& device) override;
    CastCommandResult Seek(const ReceiverDevice& device, double positionSeconds) override;
    CastCommandResult SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) override;
    CastCommandResult Load(const ReceiverDevice& device, const ReceiverLoadRequest& request) override;
    std::string AskToPlay(const ReceiverDevice& device, const std::string& fastHash, double startSeconds,
        const TrackRequest& tracks) override;

   private:
    void RemoveStreamProgressListener();

    Engine& m_engine;
    EngineCastCommands m_cast;  // before m_receivers, which uses it
    ReceiverRegistry m_receivers;
    // StreamManager's id for the transcode listener; 0 without one.
    int m_progressListenerId = 0;
};

}  // namespace mango
