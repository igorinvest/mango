#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include "../RemoteState.hpp"
#include "../pairing/PeerStore.hpp"
#include "../local/SignalPath.hpp"
#include "../signaling/SignalingClient.hpp"
#include "PeerLink.hpp"

namespace mango::remote
{

// How one paired peer's connection is doing, for the state snapshot.
struct PeerLinkStatus
{
    // "disconnected", "connecting", "handshaking", "connected", "failed",
    // "offline" (the service says the peer isn't connected),
    // "peerNeedsUpdate" or "updateRequired" (a protocol mismatch).
    std::string link = "disconnected";
    std::string peerAppVersion;
    std::optional<std::int64_t> pingMs;
};

// One module's PeerLinks, one per peer in its store. The client module's
// (Mode::Offer) offers to its sources as soon as the signaling service is
// ready, and retries with backoff while they're offline or the link drops.
// The host module's (Mode::Answer) answers offers from its clients and
// never offers. Signals from devices that aren't in the store, SDPs of the
// wrong kind for the mode, and SDPs whose signature doesn't match the key
// saved at pairing are ignored.
//
// Lives on the remote thread.
class PeerConnections
{
   public:
    enum class Mode
    {
        Offer,
        Answer,
    };

    struct Callbacks
    {
        // Something in Status changed.
        std::function<void()> onChanged;
        // A message from a Ready link that the link doesn't handle itself.
        std::function<void(const std::string& peerId, const std::string& text)> onMessage;

        // A binary frame from a Ready link.
        std::function<void(const std::string& peerId, std::string bytes)> onBinary;

        // The link finished its handshake: frames go through transport.
        std::function<void(const std::string& peerId, std::shared_ptr<LinkTransport> transport)> onLinkUp;

        // The link that was up is gone (closed, lost or replaced).
        std::function<void(const std::string& peerId)> onLinkDown;

        // The peer's new name is in the store. Not called for the name in
        // a hello, which comes before onLinkUp.
        std::function<void(const std::string& peerId)> onPeerRenamed;
    };

    // Signals go through path: local signaling for a peer seen on this
    // network, else the service.
    // The peers' names in the store follow what they tell (see
    // PeerLinkContext::onPeerNamed).
    PeerConnections(Mode mode, SessionThread& thread, const DeviceIdentity& identity, PeerStore& peers,
        SignalPath& path, Callbacks callbacks);
    ~PeerConnections();

    PeerConnections(const PeerConnections&) = delete;
    PeerConnections& operator=(const PeerConnections&) = delete;

    void SetAppVersion(std::string version) { m_context.appVersion = std::move(version); }

    // Sent in later hellos, and to every Ready link now.
    void SetDeviceName(const std::string& name);

    // Offer mode: offers to every peer that isn't connected.
    void OnSignalingReady();

    // Offer mode: peerId showed up on this network; offers to it there
    // unless its link is up (a link through the service stays).
    void OnPeerNearby(const std::string& peerId);

    // Offer mode: offers to peerId now (and keeps retrying); false if it
    // isn't in the store, or this is Answer mode.
    bool Connect(const std::string& peerId);

    // Closes the link and stops retrying until Connect or the next start.
    void Disconnect(const std::string& peerId);

    // The peer was revoked: closes its link and forgets it.
    void Forget(const std::string& peerId);

    void CloseAll();

    // The service went away (Local network only): closes the links whose
    // signals went through it. Their peers are offered to again once
    // they're seen on this network; local links stay.
    void CloseServiceLinks();

    // Answer mode. Off: offers are ignored and the links they opened are
    // closed.
    void SetInboundAllowed(bool allowed);

    // A "signal" whose payload is an offer or answer.
    void HandleSdpSignal(const std::string& from, const std::string& payloadText);

    // The service couldn't deliver the signal sent with this request ID.
    void HandleSignalError(const std::string& requestId, const std::string& code);

    // This side's offer or answer to peerId didn't get through on the
    // local network: sent again through the service, or (Offer mode, with
    // the service down) offered again once it's back.
    void HandleUndelivered(const std::string& peerId, const std::string& payloadText);

    bool Ping(const std::string& peerId);
    bool Send(const std::string& peerId, const std::string& text);

    // The initiateExample of the peer's hello while its link is Ready.
    [[nodiscard]] std::optional<std::string> HelloExample(const std::string& peerId) const;

    [[nodiscard]] PeerLinkStatus Status(const std::string& peerId) const;

    // Every peer in the store with its link's status, for the state (no
    // library fields).
    [[nodiscard]] std::vector<RemotePeerState> PeerStates() const;

   private:
    // Closes the links paired peers opened to this device.
    void CloseInbound();

    struct Retry
    {
        bool wanted = false;
        // How the last link ended, shown while there's none.
        std::string lastLink = "disconnected";
        // The failure is logged once per run of failures.
        bool failureLogged = false;
        std::chrono::seconds backoff{5};
        SessionThread::TimerId timer = 0;
    };

    void Offer(const PairedPeer& peer);
    [[nodiscard]] bool IsOlderOffer(const std::string& peerId, const SdpPayload& offer) const;
    void Answer(const PairedPeer& peer, const SdpPayload& offer);
    void SendSdp(const SdpPayload& payload);
    void OnLinkChanged(const std::string& peerId);
    void OnLinkFinished(const std::string& peerId, PeerLink::State state);
    void NoteFailure(const std::string& peerId, Retry& retry);
    void ScheduleRetry(const std::string& peerId);
    void CloseLink(const std::string& peerId);
    void RetryWhenReachable(const std::string& peerId);
    void NoteLinkDown(const std::string& peerId);
    void OnPeerNamed(const std::string& peerId, const std::string& name);

    [[nodiscard]] std::shared_ptr<PeerLink> FindLink(const std::string& peerId) const;
    [[nodiscard]] bool IsNewSession(const std::string& sessionId);

    const Mode m_mode;
    SessionThread& m_thread;
    PeerStore& m_peers;
    SignalPath& m_path;
    Callbacks m_callbacks;
    PeerLinkContext m_context;

    std::map<std::string, std::shared_ptr<PeerLink>> m_links;
    std::map<std::string, Retry> m_retries;
    bool m_inboundAllowed = true;

    // A signal's request ID → the peer it went to, to match an "offline" error.
    std::map<std::string, std::string> m_signalTargets;
    // Answer mode: when the offer of each peer's current link was made.
    std::map<std::string, std::int64_t> m_offerSentMs;

    // Session IDs already seen, so a replayed SDP is ignored.
    std::set<std::string> m_seenSessions;

    // Peers whose link is Ready, so onLinkDown is called once per onLinkUp.
    std::set<std::string> m_up;
};

}  // namespace mango::remote
