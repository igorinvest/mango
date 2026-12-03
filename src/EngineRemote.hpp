#pragma once

#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "Engine.hpp"
#include "chromecast/ChromecastControl.hpp"
#include "pipeline/playback/PlaybackEndDetector.hpp"

class StreamingSession;

namespace mango
{

class RemoteStreaming;

// Engine's calls for a video in a paired peer's library (B, the TV side;
// see LibraryEntry::remotePeerId): the same calls as for a local one, but
// the stream runs on the peer and the TV fetches it through this server's
// /remote/<peerId>/... route — or, on the peer's own network, straight from
// the peer (see remote::DirectPath).
class EngineRemote
{
   public:
    EngineRemote(StreamingSession& session, RemoteStreaming& remote);

    // fastHash names a remote entry ("remote:...").
    [[nodiscard]] static bool Is(const std::string& fastHash);

    // Starts the stream on the peer; serverUrl is the peer's own address
    // (path "direct") or ends in /remote/<peerId> (path "relay"), so
    // "<serverUrl>/stream/<streamAddress>" is what the TV plays. tracks
    // holds only what the user chose: the peer picks the rest. Blocking:
    // includes the direct probe (up to DirectPath::kProbeTimeout).
    [[nodiscard]] StreamInitiation Initiate(
        const std::string& entryId, const TrackRequest& tracks, PlaylistType playlist, const std::string& deviceKey);

    // Before a LOAD: keeps the subtitle tracks the peer can serve (active
    // -1 when it can't serve that one), tells the peer where playback
    // starts, and returns the cover's URL ("" for none).
    [[nodiscard]] std::string PrepareLoad(const std::string& entryId, const std::string& contentUrl,
        std::vector<CastSubtitleTrackRef>& tracks, int& activeTrack, double startSeconds);

    [[nodiscard]] bool CanServeSubtitle(const std::string& entryId, int subtitleTrackIndex) const;

    void ReportProgress(const std::string& entryId, double positionSeconds, int audioTrackId, int subtitleTrackId);

    // The end-of-playback rule with the entry's duration and the last
    // reported position; an end closes this server's session.
    [[nodiscard]] PlaybackEndKind Classify(const std::string& entryId, const PlayerEnd& end);

    void NoteStoppedByUser(const std::string& entryId);

    // How far the peer's conversion of entryId has got, as it last said;
    // std::nullopt before it said or while its link is down.
    [[nodiscard]] std::optional<TranscodeStatus> TranscodeStatusOf(const std::string& entryId) const;

    // The entry a TV plays from contentUrl (".../remote/<peerId>/stream/
    // <streamId>/...", or a peer's direct address this side handed out),
    // "" for anything else.
    [[nodiscard]] std::string EntryForUrl(const std::string& contentUrl) const;

    // The TV with deviceKey couldn't play entryId from the peer directly:
    // its relay serverUrl (std::nullopt when this server can't open), and
    // that peer and TV go through the relay for the rest of this run.
    [[nodiscard]] std::optional<std::string> FallBackToRelay(const std::string& entryId, const std::string& deviceKey);

   private:
    void ChoosePath(const std::string& entryId, const std::string& peerId, const std::string& deviceKey,
        StreamInitiation& payload);
    [[nodiscard]] bool FailedBefore(const std::string& peerId, const std::string& deviceKey) const;

    StreamingSession& m_session;
    RemoteStreaming& m_remote;

    // "<peerId> <deviceKey>" pairs that fell back to the relay. Kept in
    // memory only: networks change.
    mutable std::mutex m_mutex;
    std::set<std::string> m_relayOnly;
};

}  // namespace mango
