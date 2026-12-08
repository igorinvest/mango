#include "EngineRemoteHost.hpp"

#include <algorithm>
#include <format>
#include <fstream>

#include <glaze/glaze.hpp>

#include "EngineStreams.hpp"
#include "common/ErrorCode.hpp"
#include "log/Log.hpp"
#include "pipeline/library/Library.hpp"
#include "pipeline/playback/PlaybackEndDetector.hpp"
#include "pipeline/playback/PlaybackHistory.hpp"
#include "pipeline/stream/StreamManager.hpp"
#include "server/StreamingSession.hpp"

namespace mango
{

namespace
{

// The subfolder's own name, or the added folder's for its root.
std::string FolderName(const LibraryEntryLocation& location, const std::vector<LibraryFolderEntry>& folders)
{
    if (!location.folderPath.empty())
    {
        const auto slash = location.folderPath.rfind('/');
        return slash == std::string::npos ? location.folderPath : location.folderPath.substr(slash + 1);
    }
    const auto folder = std::ranges::find(folders, location.folderId, &LibraryFolderEntry::folderId);
    return folder != folders.end() ? folder->name : std::string();
}

std::vector<std::string> FolderNames(const LibraryEntry& entry, const std::vector<LibraryFolderEntry>& folders)
{
    std::vector<std::string> names;
    for (const auto& location : entry.folderLocations)
    {
        auto name = FolderName(location, folders);
        if (!name.empty() && !std::ranges::contains(names, name))
        {
            names.push_back(std::move(name));
        }
    }
    return names;
}

}  // namespace

EngineRemoteHost::EngineRemoteHost(const Engine& engine, StreamingSession& session)
    : m_engine(engine), m_session(session)
{
}

// Where the files live on this computer is none of the peer's business:
// only the names of the folders holding them go.
EngineRemoteHost::~EngineRemoteHost() { RemoveTranscodeListener(); }

std::vector<LibraryEntry> EngineRemoteHost::SharedLibrary()
{
    auto entries = m_engine.GetLibraryEntries();
    const auto folders = m_engine.GetLibraryFolders();
    for (auto& entry : entries)
    {
        entry.folderNames = FolderNames(entry, folders);
        entry.filePath.clear();
        entry.coverPath.clear();
        entry.folderLocations.clear();
    }
    return entries;
}

std::optional<std::filesystem::path> EngineRemoteHost::CoverFile(const std::string& fastHash)
{
    const auto fileRecord = Library::GetInstance().GetCachedFile(fastHash);
    if (!fileRecord || !fileRecord->coverFileName)
    {
        return std::nullopt;
    }
    return fileRecord->getMetadataFolder() / *fileRecord->coverFileName;
}

remote::HostedStream EngineRemoteHost::StartStream(const std::string& fastHash, const TrackRequest& tracks,
    const StreamTarget& target, const StreamDevice& device)
{
    remote::HostedStream hosted;
    auto& payload = hosted.initiation;
    // The peer's own stream: this computer's app keeps its own (and shows
    // only its own conversion).
    const auto owner = StreamOwner::Remote(device.id);
    PlaybackEndDetector::GetInstance().BeginSession(fastHash);

    // The forwarding adapter fetches from this server, as a TV would.
    const auto serverUrl = m_session.Open(owner);
    if (!serverUrl)
    {
        payload.error = ErrorCode::NoNetwork;
        return hosted;
    }

    payload.serverUrl = *serverUrl;
    EngineStreams::Start(payload, owner, fastHash, tracks, target, device);
    if (!payload.success)
    {
        Log::Error(LogCategory::Stream, "no remote stream started for {}: {}", fastHash, payload.error);
        m_session.NotePlaybackEnded(owner);
        return hosted;
    }

    const Log::StreamScope scope(payload.streamId);
    Log::Info(LogCategory::Stream, "{} conversion for a remote peer: {}",
        payload.startedNewTranscode ? "started a new" : "reused the running", payload.streamAddress);
    hosted.subtitleTracks = EngineStreams::ServableSubtitleTracks(owner, fastHash);
    hosted.hasCover = EngineStreams::HasCover(fastHash);
    return hosted;
}

std::optional<std::string> EngineRemoteHost::ServerUrl()
{
    const auto status = m_session.GetStatus();
    if (!status.isListening)
    {
        return std::nullopt;
    }
    return std::format("http://{}:{}", status.ip, status.port);
}

bool EngineRemoteHost::WriteDirectProbe(const std::string& streamId, const std::string& value)
{
    const auto stream = StreamManager::GetInstance().FindStream(streamId);
    if (!stream)
    {
        return false;
    }
    std::ofstream file(stream->folder / "direct-probe.txt", std::ios::binary | std::ios::trunc);
    file << value;
    return static_cast<bool>(file.flush());
}

std::string EngineRemoteHost::CurrentStreamFastHash(const std::string& peerId)
{
    const auto current = StreamManager::GetInstance().GetStream(StreamOwner::Remote(peerId));
    return current ? current->record.fastHash : std::string();
}

TranscodeStatus EngineRemoteHost::CurrentTranscode(const std::string& peerId)
{
    return CurrentConversion::LocalStatus(StreamOwner::Remote(peerId));
}

void EngineRemoteHost::SetTranscodeListener(std::function<void(const std::string& peerId)> listener)
{
    RemoveTranscodeListener();
    if (!listener)
    {
        return;
    }
    m_progressListenerId = StreamManager::GetInstance().AddProgressListener(
        [listener = std::move(listener)](const ConversionProgressEvent& event)
        {
            if (const auto peerId = event.owner.PeerId())
            {
                listener(*peerId);
            }
        });
}

void EngineRemoteHost::RemoveTranscodeListener()
{
    if (m_progressListenerId != 0)
    {
        StreamManager::GetInstance().RemoveProgressListener(m_progressListenerId);
        m_progressListenerId = 0;
    }
}

std::string EngineRemoteHost::Title(const std::string& fastHash)
{
    const auto fileRecord = Library::GetInstance().GetCachedFile(fastHash);
    return fileRecord ? fileRecord->libraryName : fastHash;
}

void EngineRemoteHost::PlaybackStarted(const std::string& fastHash, double startSeconds)
{
    PlaybackHistory::GetInstance().BeginSession(fastHash, startSeconds);
}

void EngineRemoteHost::ReportPlaybackProgress(const std::string& peerId, const std::string& fastHash,
    double positionSeconds, int audioTrackId, int subtitleTrackId)
{
    PlaybackHistory::GetInstance().Report(fastHash, positionSeconds, audioTrackId, subtitleTrackId);

    // Like a TV status poll here: a paused TV fetches nothing, but its
    // stream must stay reachable.
    if (CurrentStreamFastHash(peerId) == fastHash)
    {
        m_session.NoteStillPlaying(StreamOwner::Remote(peerId));
    }
}

void EngineRemoteHost::PlaybackEnded(const std::string& peerId, const std::string& fastHash)
{
    if (CurrentStreamFastHash(peerId) == fastHash)
    {
        Log::Info(LogCategory::Remote, "the peer's playback of {} ended", fastHash);
        m_session.NotePlaybackEnded(StreamOwner::Remote(peerId));
    }
}

}  // namespace mango
