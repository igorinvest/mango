#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "../forwarding/ForwardingAdapter.hpp"
#include "ControlMessages.hpp"
#include "RemoteHost.hpp"
#include "threading/CastWorker.hpp"
#include "threading/SessionThread.hpp"

namespace mango::remote
{

// A's side of remote playback: answers its relay peers' control messages
// (initiate, playbackStart, playbackProgress, playbackEnded) by calling the engine
// through RemoteHost, and serves /library and /library-cover/<fastHash> to
// their ForwardingAdapter. The channel's pairing is the only authorization:
// only messages from relay peers get here. While a peer's stream is this
// side's current conversion, sends the peer its transcodeStatus each time
// its progress changes (RemoteHost::SetTranscodeListener), and again when
// its link comes back up.
//
// Lives on the remote thread; a stream start runs on its own worker.
class RemoteSource
{
   public:
    struct Callbacks
    {
        // Sends text to peerId's link.
        std::function<void(const std::string& peerId, const std::string& text)> send;

        // "remoteStreamStarted", with the file's title. A peer's stream
        // never stops this side's own (see StreamOwner).
        std::function<void(const std::string& code, const std::string& peerId, const std::string& file)> onNotice;

        // The peer's name, for its stream's folder. On the remote thread.
        std::function<std::string(const std::string& peerId)> nameOf;
    };

    RemoteSource(SessionThread& thread, Callbacks callbacks);
    ~RemoteSource();

    RemoteSource(const RemoteSource&) = delete;
    RemoteSource& operator=(const RemoteSource&) = delete;

    // Before the first message. Any thread.
    void SetHost(std::shared_ptr<RemoteHost> host);

    // peerId's link is up again: it's told its conversion's status, which
    // it may have missed while the link was down.
    void OnLinkUp(const std::string& peerId);

    // A message of this type from a relay peer; false when it isn't one
    // this class handles.
    bool HandleMessage(const std::string& peerId, const std::string& type, const std::string& text);

    // For each relay peer's ForwardingAdapter. Safe from any thread.
    [[nodiscard]] ForwardingAdapter::Host AdapterHost();

   private:
    void Initiate(const std::string& peerId, const InitiateRequest& request);
    void OnPlaybackStart(const std::string& peerId, const PlaybackStart& start);
    void OnPlaybackEnded(const std::string& peerId, const PlaybackEnded& ended);
    void OnPlaybackProgress(const std::string& peerId, const PlaybackProgress& progress);
    [[nodiscard]] InitiateResult Start(RemoteHost& host, const InitiateRequest& request, const StreamDevice& device);
    static void OfferDirect(RemoteHost& host, const StreamInitiation& initiation, InitiateResult& result);
    void OnStarted(const std::string& peerId, const std::string& fastHash, const std::string& previous,
        const InitiateResult& result);
    void NoticeStarted(const std::string& peerId, const std::string& fastHash, const std::string& previous);

    // A stream a peer started, whose conversion it's told about.
    struct PeerStream
    {
        std::string fastHash;
        bool ended = false;
    };

    void TrackConversion(const std::string& peerId, const std::string& fastHash);
    void NoteEnded(const std::string& peerId, const std::string& fastHash);
    // Tells peerId how its conversion is doing, if it's tracked.
    void SendTranscodeStatus(const std::string& peerId);
    // false once there's nothing more to tell the peer: its file isn't the
    // current conversion any more, or it ended and the conversion is done.
    [[nodiscard]] bool SendTranscodeStatus(
        RemoteHost& host, const std::string& peerId, const PeerStream& stream, const TranscodeStatus& status);
    // Has the host's transcode events posted here, for SendTranscodeStatus.
    void ListenToTranscodes(RemoteHost& host);

    // On any thread (the adapter's).
    [[nodiscard]] std::optional<LocalResponse> LocalRoute(const std::string& path);
    [[nodiscard]] LocalResponse LibraryResponse(RemoteHost& host);
    [[nodiscard]] std::optional<LocalResponse> CoverResponse(RemoteHost& host, const std::string& fastHash);

    [[nodiscard]] std::shared_ptr<RemoteHost> Host() const;

    SessionThread& m_thread;
    Callbacks m_callbacks;

    mutable std::mutex m_hostMutex;
    std::shared_ptr<RemoteHost> m_host;

    // By peer id; one stream each, the last it started.
    std::map<std::string, PeerStream> m_peerStreams;

    // Posted tasks hold it weakly: dropped once this is gone.
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);

    CastWorker m_worker{"remote stream start"};
};

}  // namespace mango::remote
