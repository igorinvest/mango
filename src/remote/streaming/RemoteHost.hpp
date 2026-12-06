#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "../../Engine.hpp"
#include "../../pipeline/stream/target/StreamTarget.hpp"

namespace mango::remote
{

// A started (or reused) stream for a remote peer, with what B needs to
// hand it to the TV.
struct HostedStream
{
    StreamInitiation initiation;
    // The text subtitle tracks this side can serve: the ones B may declare.
    std::vector<int> subtitleTracks;
    bool hasCover = false;
};

// What remote streaming needs from the engine on A, the library side.
// Engine implements it (see EngineRemoteHost); tests use a fake. Calls
// marked blocking are only made off the remote thread.
class RemoteHost
{
   public:
    virtual ~RemoteHost() = default;

    // The library, as a paired peer may see it: no local paths.
    virtual std::vector<LibraryEntry> SharedLibrary() = 0;

    // fastHash's cover image file, if it has one.
    virtual std::optional<std::filesystem::path> CoverFile(const std::string& fastHash) = 0;

    // Starts fastHash with exactly this target, never this side's own
    // settings, and opens the HTTP server it's fetched from. tracks holds
    // what the peer's user chose; this side picks the rest, from its own
    // preferences and memory. device is the peer that asked (kind
    // "remote", id its peerId): the stream is that peer's own, next to
    // this side's and other peers' (see StreamOwner), in its folder.
    // Blocking.
    virtual HostedStream StartStream(const std::string& fastHash, const TrackRequest& tracks,
        const StreamTarget& target, const StreamDevice& device) = 0;

    // "http://<ip>:<port>" while the HTTP server listens.
    virtual std::optional<std::string> ServerUrl() = 0;

    // Writes value as direct-probe.txt into streamId's folder, so it's
    // served at /stream/<streamId>/direct-probe.txt; false when streamId
    // isn't a running stream or the file can't be written.
    virtual bool WriteDirectProbe(const std::string& streamId, const std::string& value) = 0;

    // The library file peerId's stream plays; empty when none.
    virtual std::string CurrentStreamFastHash(const std::string& peerId) = 0;

    // How far peerId's conversion has got (see
    // Engine::GetTranscodeStatusJson).
    virtual TranscodeStatus CurrentTranscode(const std::string& peerId) = 0;
    virtual std::string Title(const std::string& fastHash) = 0;

    virtual void PlaybackStarted(const std::string& fastHash, double startSeconds) = 0;

    // Every status poll on peerId's side, playing or paused: also keeps
    // this side's HTTP server open for its stream.
    virtual void ReportPlaybackProgress(const std::string& peerId, const std::string& fastHash,
        double positionSeconds, int audioTrackId, int subtitleTrackId) = 0;

    // peerId's TV finished or stopped fastHash.
    virtual void PlaybackEnded(const std::string& peerId, const std::string& fastHash) = 0;
};

}  // namespace mango::remote
