#include "EngineSessionBackend.hpp"

#include <glaze/glaze.hpp>

#include "CurrentConversion.hpp"
#include "Engine.hpp"
#include "common/ErrorCode.hpp"
#include "configuration/Settings.hpp"
#include "configuration/TrackPreferencesStore.hpp"
#include "file/File.hpp"
#include "media/MediaBackend.hpp"
#include "pipeline/library/Library.hpp"
#include "pipeline/playback/FolderTrackMemory.hpp"
#include "pipeline/playback/PlaybackHistory.hpp"
#include "pipeline/stream/StreamManager.hpp"
#include "pipeline/stream/profiles/ProfileFiles.hpp"
#include "pipeline/stream/target/DeviceKind.hpp"
#include "receivers/PeerReceiver.hpp"
#include "remote/RemoteCore.hpp"
#include "remote/RemoteStreaming.hpp"

namespace mango
{

namespace
{

constexpr auto kLogDebugKey = "logDebug";
constexpr auto kShowSystemNotificationsKey = "showSystemNotifications";
constexpr auto kSearchChromecastKey = "searchChromecast";
constexpr auto kSearchDlnaKey = "searchDlna";
constexpr auto kShowLocalPlayerKey = "showLocalPlayer";

// settings.json's key for a device kind's switch; nullptr for none.
const char* DeviceKindKey(const std::string& kind)
{
    if (kind == DeviceKind::Chromecast)
    {
        return kSearchChromecastKey;
    }
    if (kind == DeviceKind::Dlna)
    {
        return kSearchDlnaKey;
    }
    return kind == DeviceKind::LocalPlayerSwitch ? kShowLocalPlayerKey : nullptr;
}
// A remote notice's fields as the catalog's params (see NoticeCode); empty
// ones are left out, items are joined with ", ".
NoticeParams RemoteNoticeParams(const RemoteNotice& notice)
{
    std::string items;
    for (const auto& item : notice.items)
    {
        items += (items.empty() ? "" : ", ") + item;
    }

    NoticeParams params;
    for (const auto& [name, value] : {std::pair<const char*, const std::string&>{"peer", notice.peer},
             {"reason", notice.reason}, {"file", notice.file}, {"items", items}, {"device", notice.device}})
    {
        if (!value.empty())
        {
            params.emplace(name, value);
        }
    }
    return params;
}

}  // namespace

EngineSessionBackend::EngineSessionBackend(Engine& engine)
    : m_engine(engine), m_cast(engine), m_receivers(m_cast, engine.GetRemote())
{
}

EngineSessionBackend::~EngineSessionBackend() { RemoveStreamProgressListener(); }

ServerStatus EngineSessionBackend::GetStatus() { return m_engine.GetStatus(); }

// This device's library, then the paired devices' (see
// RemoteStreaming::GetLibraryEntries).
std::vector<LibraryEntry> EngineSessionBackend::GetLibraryEntries()
{
    auto entries = m_engine.GetLibraryEntries();
    auto remote = m_engine.GetRemote().GetLibraryEntries();
    entries.insert(entries.end(), std::make_move_iterator(remote.begin()), std::make_move_iterator(remote.end()));
    return entries;
}

std::vector<LibraryFolderEntry> EngineSessionBackend::GetLibraryFolders()
{
    return m_engine.GetLibraryFolders();
}

LibraryScanInfo EngineSessionBackend::GetScanStatus()
{
    return m_engine.GetLibraryScanStatus();
}

TranscodeStatus EngineSessionBackend::GetTranscodeStatus()
{
    return m_engine.GetTranscodeStatus();
}

TranscodeStatus EngineSessionBackend::GetPeerTranscodeStatus(const ReceiverDevice& device)
{
    const auto peerId = PeerReceiver::PeerIdOf(device.receiverId);
    return peerId ? CurrentConversion::LocalStatus(StreamOwner::Remote(*peerId)) : TranscodeStatus{};
}

double EngineSessionBackend::SecondsSinceLastStreamRequest() { return m_engine.GetSecondsSinceLastStreamRequest(); }

void EngineSessionBackend::SelectFile() { m_engine.SelectFile(); }

void EngineSessionBackend::SelectFolder() { m_engine.SelectFolder(); }

bool EngineSessionBackend::AddFile(const std::string& path) { return m_engine.AddFile(path); }

void EngineSessionBackend::AddFolder(const std::string& path) { m_engine.AddFolder(path); }

void EngineSessionBackend::RescanLibraryFolders() { m_engine.RescanLibraryFolders(); }

SettingsState EngineSessionBackend::ReadSettings()
{
    const auto preferences = TrackPreferencesStore::Get();
    return SettingsState{
        .videoTranscodeMode = m_engine.GetVideoTranscodeMode(),
        .encodingPreset = m_engine.GetEncodingPreset(),
        .autoplayNextInFolder = m_engine.GetAutoplayNextInFolder(),
        .listenOnlyWhileStreaming = m_engine.GetListenOnlyWhileStreaming(),
        .oneStreamAtATime = m_engine.GetOneStreamAtATime(),
        .skipIntrosAndCredits = m_engine.GetSkipIntrosAndCredits(),
        .dlnaServerEnabled = m_engine.GetDlnaServerEnabled(),
        .searchChromecast = Settings::GetBoolSetting(kSearchChromecastKey).value_or(true),
        .searchDlna = Settings::GetBoolSetting(kSearchDlnaKey).value_or(true),
        .showLocalPlayer = Settings::GetBoolSetting(kShowLocalPlayerKey).value_or(true),
        .librarySortOrder = ReadSessionSetting("librarySortOrder").value_or("dateAdded"),
        .logDebug = Settings::GetBoolSetting(kLogDebugKey).value_or(false),
        .showSystemNotifications = Settings::GetBoolSetting(kShowSystemNotificationsKey).value_or(false),
        .audioLanguages = preferences.audioLanguages,
        .subtitleMode = std::string(SubtitleModes::ToString(preferences.subtitleMode)),
        .subtitleLanguages = preferences.subtitleLanguages,
    };
}

std::optional<std::string> EngineSessionBackend::ReadSessionSetting(const std::string& key)
{
    return Settings::GetStringSetting(key);
}

void EngineSessionBackend::WriteSessionSetting(const std::string& key, const std::string& value)
{
    Settings::SetStringSetting(key, value);
}

void EngineSessionBackend::SetVideoTranscodeMode(const std::string& mode) { m_engine.SetVideoTranscodeMode(mode); }

void EngineSessionBackend::SetEncodingPreset(const std::string& preset) { m_engine.SetEncodingPreset(preset); }

void EngineSessionBackend::SetAutoplayNextInFolder(bool enabled) { m_engine.SetAutoplayNextInFolder(enabled); }

void EngineSessionBackend::SetListenOnlyWhileStreaming(bool enabled) { m_engine.SetListenOnlyWhileStreaming(enabled); }

void EngineSessionBackend::SetOneStreamAtATime(bool enabled) { m_engine.SetOneStreamAtATime(enabled); }

void EngineSessionBackend::SetSkipIntrosAndCredits(bool enabled) { m_engine.SetSkipIntrosAndCredits(enabled); }

void EngineSessionBackend::SetDlnaServerEnabled(bool enabled) { m_engine.SetDlnaServerEnabled(enabled); }

void EngineSessionBackend::SetDeviceKindEnabled(const std::string& kind, bool enabled)
{
    if (const auto* key = DeviceKindKey(kind))
    {
        Settings::SetBoolSetting(key, enabled);
    }
}

void EngineSessionBackend::SetLogDebug(bool enabled) { Settings::SetBoolSetting(kLogDebugKey, enabled); }

void EngineSessionBackend::SetShowSystemNotifications(bool enabled)
{
    Settings::SetBoolSetting(kShowSystemNotificationsKey, enabled);
}

void EngineSessionBackend::SetAudioLanguages(const std::vector<std::string>& codes)
{
    TrackPreferencesStore::SetAudioLanguages(codes);
}

void EngineSessionBackend::SetSubtitleMode(SubtitleMode mode) { TrackPreferencesStore::SetSubtitleMode(mode); }

void EngineSessionBackend::SetSubtitleLanguages(const std::vector<std::string>& codes)
{
    TrackPreferencesStore::SetSubtitleLanguages(codes);
}

void EngineSessionBackend::ForgetFolderTracks() { FolderTrackMemory::GetInstance().Clear(); }

void EngineSessionBackend::SetChangeListeners(std::function<void()> onLibrary, std::function<void()> onSettings)
{
    Library::GetInstance().SetChangeListener(onLibrary);
    PlaybackHistory::GetInstance().SetChangeListener(onLibrary);
    FolderTrackMemory::GetInstance().SetChangeListener(onLibrary);
    m_engine.GetRemote().SetLibraryChangedHandler(onLibrary);
    Settings::SetChangeListener(std::move(onSettings));
}

void EngineSessionBackend::SetFileResetListener(FileResetListener listener)
{
    if (!listener)
    {
        ProfileFiles::SetQuarantineListener({});
        return;
    }
    ProfileFiles::SetQuarantineListener(
        [listener = std::move(listener)](const std::filesystem::path& file, const std::filesystem::path& backup)
        { listener(File::ToUtf8(file.filename()), File::ToUtf8(backup.filename())); });
}

void EngineSessionBackend::SetRemoteNoticeListener(RemoteNoticeListener listener)
{
    if (!listener)
    {
        m_engine.GetRemote().SetNoticeHandler({});
        return;
    }
    m_engine.GetRemote().SetNoticeHandler([listener = std::move(listener)](const RemoteNotice& notice)
        { listener(notice.code, RemoteNoticeParams(notice)); });
}

void EngineSessionBackend::SetTranscodeListener(std::function<void()> listener)
{
    RemoveStreamProgressListener();
    m_engine.GetRemote().Core().Playback().SetTranscodeListener(listener);
    if (listener)
    {
        m_progressListenerId = StreamManager::GetInstance().AddProgressListener(
            [listener = std::move(listener)](const ConversionProgressEvent&) { listener(); });
    }
}

void EngineSessionBackend::RemoveStreamProgressListener()
{
    if (m_progressListenerId != 0)
    {
        StreamManager::GetInstance().RemoveProgressListener(m_progressListenerId);
        m_progressListenerId = 0;
    }
}

bool EngineSessionBackend::MediaToolsMissing() { return !MediaBackends::Get().HasTools(); }

StreamInitiation EngineSessionBackend::InitiateStream(const std::string& fastHash, const TrackRequest& tracks,
    PlaylistType playlist, const std::string& deviceKey, const StreamDevice& device)
{
    return m_engine.InitiateStream(fastHash, tracks, playlist, deviceKey, device);
}

int EngineSessionBackend::StreamStartDelayMs() { return m_engine.GetStreamStartDelayMs(); }

bool EngineSessionBackend::IsStreamStartReady() { return m_engine.IsStreamStartReady(); }

void EngineSessionBackend::ReportPlaybackProgress(
    const std::string& fastHash, double positionSeconds, int audioTrackId, int subtitleTrackId)
{
    m_engine.ReportPlaybackProgress(fastHash, positionSeconds, audioTrackId, subtitleTrackId);
}

PlaybackEndKind EngineSessionBackend::ClassifyCastEnd(const std::string& fastHash, const CastPlaybackStatus& status)
{
    return m_engine.ClassifyCastPlaybackEnd(fastHash, status);
}

PlaybackEndKind EngineSessionBackend::ClassifyLocalEnd(
    const std::string& fastHash, double positionSeconds, const std::string& endReason)
{
    return m_engine.ClassifyLocalPlaybackEnd(fastHash, positionSeconds, endReason);
}

void EngineSessionBackend::NotifyStoppedByUser(const std::string& fastHash)
{
    m_engine.NotifyPlaybackStoppedByUser(fastHash);
}

std::optional<std::string> EngineSessionBackend::FallBackToRelay(
    const std::string& fastHash, const std::string& deviceKey)
{
    auto serverUrl = m_engine.FallBackToRelay(fastHash, deviceKey);
    return serverUrl.empty() ? std::nullopt : std::optional(std::move(serverUrl));
}

ReceiverDiscovery EngineSessionBackend::DiscoverDevices(const std::vector<std::string>& kinds)
{
    return m_receivers.Scan(kinds);
}

std::vector<ReceiverDevice> EngineSessionBackend::PeerTargetDevices() { return m_receivers.PeerDevices(); }

CastPlaybackStatus EngineSessionBackend::QueryStatus(const ReceiverDevice& device)
{
    if (auto* receiver = m_receivers.For(device.kind))
    {
        return receiver->QueryStatus(device);
    }
    CastPlaybackStatus unreachable;
    unreachable.state = CastPlaybackState::Unreachable;
    return unreachable;
}

CastCommandResult EngineSessionBackend::Play(const ReceiverDevice& device)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->Play(device) : CastCommandResult::Unreachable;
}

CastCommandResult EngineSessionBackend::Pause(const ReceiverDevice& device)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->Pause(device) : CastCommandResult::Unreachable;
}

CastCommandResult EngineSessionBackend::Stop(const ReceiverDevice& device)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->Stop(device) : CastCommandResult::Unreachable;
}

CastCommandResult EngineSessionBackend::Seek(const ReceiverDevice& device, double positionSeconds)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->Seek(device, positionSeconds) : CastCommandResult::Unreachable;
}

CastCommandResult EngineSessionBackend::SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->SetSubtitleTrack(device, fastHash, index) : CastCommandResult::Unreachable;
}

CastCommandResult EngineSessionBackend::Load(const ReceiverDevice& device, const ReceiverLoadRequest& request)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->Load(device, request) : CastCommandResult::Unreachable;
}

std::string EngineSessionBackend::AskToPlay(
    const ReceiverDevice& device, const std::string& fastHash, double startSeconds, const TrackRequest& tracks)
{
    auto* receiver = m_receivers.For(device.kind);
    return receiver ? receiver->AskToPlay(device, fastHash, startSeconds, tracks) : std::string(ErrorCode::Unavailable);
}

}  // namespace mango
