#pragma once

#include "CurrentConversion.hpp"
#include "remote/streaming/RemoteHost.hpp"

class StreamingSession;

namespace mango
{

// Remote streaming's way into this engine on A, the library side: the
// library without local paths, stream starts with the peer's target, and
// the watch history of the peer's playback.
class EngineRemoteHost final : public remote::RemoteHost
{
   public:
    EngineRemoteHost(const Engine& engine, StreamingSession& session);
    ~EngineRemoteHost() override;

    EngineRemoteHost(const EngineRemoteHost&) = delete;
    EngineRemoteHost& operator=(const EngineRemoteHost&) = delete;

    std::vector<LibraryEntry> SharedLibrary() override;
    std::optional<std::filesystem::path> CoverFile(const std::string& fastHash) override;
    remote::HostedStream StartStream(const std::string& fastHash, const TrackRequest& tracks,
        const StreamTarget& target, const StreamDevice& device) override;
    std::optional<std::string> ServerUrl() override;
    bool WriteDirectProbe(const std::string& streamId, const std::string& value) override;
    std::string CurrentStreamFastHash(const std::string& peerId) override;
    TranscodeStatus CurrentTranscode(const std::string& peerId) override;
    void SetTranscodeListener(std::function<void(const std::string& peerId)> listener) override;
    std::string Title(const std::string& fastHash) override;
    void PlaybackStarted(const std::string& fastHash, double startSeconds) override;
    void ReportPlaybackProgress(const std::string& peerId, const std::string& fastHash, double positionSeconds,
        int audioTrackId, int subtitleTrackId) override;
    void PlaybackEnded(const std::string& peerId, const std::string& fastHash) override;

   private:
    void RemoveTranscodeListener();

    const Engine& m_engine;
    StreamingSession& m_session;
    // StreamManager's id for the transcode listener; 0 without one.
    int m_progressListenerId = 0;
};

}  // namespace mango
