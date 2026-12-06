#include "PeerConnections.hpp"

#include <algorithm>
#include <ranges>

#include "../../configuration/Settings.hpp"
#include "../../log/Log.hpp"
#include "../signaling/SignalingMessages.hpp"

namespace mango::remote
{

namespace
{

// Public STUN only: no TURN in v1 (see signal/README.md).
const std::vector<std::string> kIceServers{
    "stun:stun.cloudflare.com:3478",
    "stun:stun.l.google.com:19302",
};

constexpr std::chrono::seconds kFirstBackoff{5};
// Doubles from kFirstBackoff after each failure, up to the longest wait
// ("remoteRetryMaxSeconds" in settings.json). A source on this network
// connects as soon as it's seen, whatever the wait.
constexpr auto kMaxBackoffKey = "remoteRetryMaxSeconds";
constexpr int kDefaultMaxBackoffSeconds = 900;
constexpr int kLongestMaxBackoffSeconds = 24 * 60 * 60;

std::chrono::seconds MaxBackoff()
{
    const auto seconds = Settings::GetIntSetting(kMaxBackoffKey).value_or(kDefaultMaxBackoffSeconds);
    return std::chrono::seconds(
        std::clamp(seconds, static_cast<int>(kFirstBackoff.count()), kLongestMaxBackoffSeconds));
}

// Bounds m_signalTargets: a request ID is only useful until its error comes back.
constexpr std::size_t kMaxTrackedSignals = 64;

std::string NewSessionId() { return Crypto::Base64UrlEncode(Crypto::RandomBytes(12)); }

}  // namespace

PeerConnections::PeerConnections(Mode mode, SessionThread& thread, const DeviceIdentity& identity,
    PeerStore& peers, SignalPath& path, Callbacks callbacks)
    : m_mode(mode),
      m_thread(thread),
      m_peers(peers),
      m_path(path),
      m_callbacks(std::move(callbacks)),
      m_context{.thread = thread,
          .identity = identity,
          .appVersion = {},
          .iceServers = kIceServers,
          .sendSdp = [this](const SdpPayload& payload) { SendSdp(payload); },
          .onChanged = [this](const std::string& peerId) { OnLinkChanged(peerId); },
          .onMessage = [this](const std::string& peerId, const std::string& text) {
              if (m_callbacks.onMessage)
              {
                  m_callbacks.onMessage(peerId, text);
              }
          },
          .onBinary = [this](const std::string& peerId, std::string bytes) {
              if (m_callbacks.onBinary)
              {
                  m_callbacks.onBinary(peerId, std::move(bytes));
              }
          },
          .deviceName = {},
          .onPeerNamed = [this](const std::string& peerId, const std::string& name) { OnPeerNamed(peerId, name); }}
{
}

PeerConnections::~PeerConnections() { CloseAll(); }

void PeerConnections::OnSignalingReady()
{
    if (m_mode != Mode::Offer)
    {
        return;
    }
    for (const auto& peer : m_peers.All())
    {
        Connect(peer.deviceId);
    }
}

void PeerConnections::OnPeerNearby(const std::string& peerId)
{
    const auto link = FindLink(peerId);
    if (m_mode != Mode::Offer || !m_peers.Find(peerId) || (link && link->GetState() == PeerLink::State::Ready))
    {
        return;
    }
    // A link still connecting through the service is replaced.
    CloseLink(peerId);
    Connect(peerId);
}

bool PeerConnections::Connect(const std::string& peerId)
{
    const auto* peer = m_peers.Find(peerId);
    if (!peer || m_mode != Mode::Offer)
    {
        return false;
    }

    auto& retry = m_retries[peerId];
    retry.wanted = true;
    m_thread.Cancel(std::exchange(retry.timer, 0));

    const auto link = FindLink(peerId);
    if (link && !PeerLink::IsFinished(link->GetState()))
    {
        return true;
    }
    Offer(*peer);
    return true;
}

void PeerConnections::Disconnect(const std::string& peerId)
{
    auto& retry = m_retries[peerId];
    retry.wanted = false;
    retry.lastLink = "disconnected";
    m_thread.Cancel(std::exchange(retry.timer, 0));
    CloseLink(peerId);
    m_callbacks.onChanged();
}

void PeerConnections::Forget(const std::string& peerId)
{
    Disconnect(peerId);
    m_retries.erase(peerId);
}

void PeerConnections::CloseAll()
{
    for (auto& [peerId, retry] : m_retries)
    {
        m_thread.Cancel(std::exchange(retry.timer, 0));
        retry.wanted = false;
    }
    auto links = std::exchange(m_links, {});
    for (auto& [peerId, link] : links)
    {
        link->Close();
        NoteLinkDown(peerId);
    }
}

void PeerConnections::CloseServiceLinks()
{
    std::vector<std::string> closing;
    for (const auto& [peerId, link] : m_links)
    {
        if (!link->IsOnLan())
        {
            closing.push_back(peerId);
        }
    }
    for (const auto& peerId : closing)
    {
        Log::Info(LogCategory::Remote, "closing {}'s link: it went through the service", peerId.substr(0, 8));
        CloseLink(peerId);
        RetryWhenReachable(peerId);
    }
    if (!closing.empty())
    {
        m_callbacks.onChanged();
    }
}

// A peer still wanted is offered to now if it's on this network; else
// OnPeerNearby does it when it shows up.
void PeerConnections::RetryWhenReachable(const std::string& peerId)
{
    const auto retry = m_retries.find(peerId);
    if (retry == m_retries.end() || !retry->second.wanted)
    {
        return;
    }
    retry->second.lastLink = "disconnected";
    if (m_path.CanReach(peerId))
    {
        Connect(peerId);
    }
}

void PeerConnections::SetInboundAllowed(bool allowed)
{
    m_inboundAllowed = allowed;
    if (!allowed)
    {
        CloseInbound();
    }
}

void PeerConnections::CloseInbound()
{
    std::vector<std::string> inbound;
    for (const auto& [peerId, link] : m_links)
    {
        if (!link->IsOfferer())
        {
            inbound.push_back(peerId);
        }
    }
    for (const auto& peerId : inbound)
    {
        Log::Info(LogCategory::Remote, "closing {}'s link: remote streaming isn't allowed", peerId.substr(0, 8));
        Disconnect(peerId);
    }
}

void PeerConnections::HandleSdpSignal(const std::string& from, const std::string& payloadText)
{
    const auto* peer = m_peers.Find(from);
    const auto payload = signaling::Read<SdpPayload>(payloadText);
    if (!peer || !payload)
    {
        Log::Debug(LogCategory::Remote, "ignored a signal from {}: {}", from.substr(0, 8),
            peer ? "not an SDP" : "not paired");
        return;  // Not paired (or revoked): ignored.
    }
    Log::Debug(LogCategory::Remote, "{} from {} (session {})", payload->kind, peer->name, payload->sessionId);

    if (payload->from != from ||
        !SdpEnvelope::Verify(*payload, peer->publicKey, m_context.identity.DeviceId(), SdpEnvelope::NowUnixSeconds()))
    {
        Log::Warning(LogCategory::Remote, "ignored an {} with a bad signature from {}", payload->kind, peer->name);
        return;
    }

    // Only a client offers, and only to a host.
    if (payload->kind != (m_mode == Mode::Answer ? "offer" : "answer"))
    {
        Log::Debug(LogCategory::Remote, "ignored an {} from {}: wrong side", payload->kind, peer->name);
        return;
    }

    if (payload->kind == "offer")
    {
        if (!m_inboundAllowed)
        {
            Log::Info(LogCategory::Remote, "ignored {}'s offer: remote streaming isn't allowed", peer->name);
            return;
        }
        if (IsNewSession(payload->sessionId))
        {
            Answer(*peer, *payload);
        }
        else
        {
            Log::Debug(LogCategory::Remote, "ignored {}'s offer: session {} already seen", peer->name,
                payload->sessionId);
        }
        return;
    }

    const auto link = FindLink(from);
    if (!link || link->SessionId() != payload->sessionId)
    {
        Log::Debug(LogCategory::Remote, "ignored {}'s answer for session {}: {}", peer->name, payload->sessionId,
            link ? "the link is on session " + link->SessionId() : std::string("no link"));
        return;
    }
    link->HandleSdp(*payload);
}

void PeerConnections::HandleSignalError(const std::string& requestId, const std::string& code)
{
    const auto target = m_signalTargets.find(requestId);
    if (target == m_signalTargets.end())
    {
        Log::Debug(LogCategory::Remote, "{} for request {}: not a signal of these links", code, requestId);
        return;
    }
    const auto peerId = target->second;
    m_signalTargets.erase(target);

    if (code != "offline")
    {
        Log::Warning(LogCategory::Remote, "signal to {} failed: {}", peerId.substr(0, 8), code);
    }
    else
    {
        Log::Debug(LogCategory::Remote, "signal to {}: offline", peerId.substr(0, 8));
    }

    auto& retry = m_retries[peerId];
    retry.lastLink = code == "offline" ? "offline" : "failed";
    CloseLink(peerId);
    ScheduleRetry(peerId);
    m_callbacks.onChanged();
}

void PeerConnections::HandleUndelivered(const std::string& peerId, const std::string& payloadText)
{
    const auto payload = signaling::Read<SdpPayload>(payloadText);
    const auto link = FindLink(peerId);
    if (!payload || !link || link->SessionId() != payload->sessionId || PeerLink::IsFinished(link->GetState()))
    {
        return;  // Already replaced or gone.
    }

    if (m_path.RouteTo(peerId) == SignalPath::Route::Service)
    {
        Log::Info(LogCategory::Remote, "{} to {} didn't get through on this network; sending it through the service",
            payload->kind, peerId.substr(0, 8));
        SendSdp(*payload);
        return;
    }
    if (m_mode == Mode::Offer)
    {
        Log::Info(LogCategory::Remote, "offer to {} didn't get through; offering again", peerId.substr(0, 8));
        CloseLink(peerId);
        ScheduleRetry(peerId);
        m_callbacks.onChanged();
    }
}

bool PeerConnections::Ping(const std::string& peerId)
{
    const auto link = FindLink(peerId);
    if (!link || link->GetState() != PeerLink::State::Ready)
    {
        return false;
    }
    link->Ping();
    return true;
}

bool PeerConnections::Send(const std::string& peerId, const std::string& text)
{
    const auto link = FindLink(peerId);
    return link && link->Send(text);
}

std::optional<std::string> PeerConnections::HelloExample(const std::string& peerId) const
{
    const auto link = FindLink(peerId);
    if (!link || link->GetState() != PeerLink::State::Ready || !link->PeerHelloMessage())
    {
        return std::nullopt;
    }
    return link->PeerHelloMessage()->initiateExample.str;
}

void PeerConnections::SetDeviceName(const std::string& name)
{
    m_context.deviceName = name;
    const auto message = Hello::MakeName(name);
    for (const auto& link : m_links | std::views::values)
    {
        link->Send(message);
    }
}

void PeerConnections::OnPeerNamed(const std::string& peerId, const std::string& name)
{
    const auto old = m_peers.NameOf(peerId);
    if (!m_peers.Rename(peerId, name))
    {
        return;
    }
    Log::Info(LogCategory::Remote, "{} is now called {}", old, name);
    if (m_up.contains(peerId) && m_callbacks.onPeerRenamed)
    {
        m_callbacks.onPeerRenamed(peerId);
    }
    m_callbacks.onChanged();
}

PeerLinkStatus PeerConnections::Status(const std::string& peerId) const
{
    PeerLinkStatus status;
    if (const auto retry = m_retries.find(peerId); retry != m_retries.end())
    {
        status.link = retry->second.lastLink;
    }

    if (const auto link = FindLink(peerId))
    {
        if (!PeerLink::IsFinished(link->GetState()))
        {
            status.link = PeerLink::ToString(link->GetState());
        }
        if (const auto& hello = link->PeerHelloMessage())
        {
            status.peerAppVersion = hello->appVersion;
        }
        if (const auto ping = link->LastPing())
        {
            status.pingMs = ping->count();
        }
    }
    return status;
}

std::vector<RemotePeerState> PeerConnections::PeerStates() const
{
    std::vector<RemotePeerState> states;
    for (const auto& peer : m_peers.All())
    {
        const auto status = Status(peer.deviceId);
        states.push_back({.deviceId = peer.deviceId,
            .name = peer.name,
            .pairedAtUnixSeconds = peer.pairedAtUnixSeconds,
            .link = status.link,
            .peerAppVersion = status.peerAppVersion,
            .pingMs = status.pingMs,
            .library = "none",
            .libraryCount = 0,
            .pushAllowed = peer.allowPush,
            .receiverTargets = {}});
    }
    return states;
}

void PeerConnections::Offer(const PairedPeer& peer)
{
    CloseLink(peer.deviceId);
    auto link = PeerLink::Create(m_context, peer, true, NewSessionId(), m_path.IsLocal(peer.deviceId));
    m_links[peer.deviceId] = link;
    link->Start();
    m_callbacks.onChanged();
}

void PeerConnections::Answer(const PairedPeer& peer, const SdpPayload& offer)
{
    if (IsOlderOffer(peer.deviceId, offer))
    {
        Log::Debug(LogCategory::Remote, "ignored {}'s offer for session {}: a later one came first", peer.name,
            offer.sessionId);
        return;
    }
    // A new offer replaces whatever link there was: the peer restarted.
    CloseLink(peer.deviceId);
    m_offerSentMs[peer.deviceId] = offer.sentMs;
    auto link = PeerLink::Create(m_context, peer, false, offer.sessionId, m_path.IsLocal(peer.deviceId));
    m_links[peer.deviceId] = link;
    link->Start();
    link->HandleSdp(offer);
    m_callbacks.onChanged();
}

// The peer made it before the offer of the link still in use: it went the
// slow way (through the service) and the peer has offered again since.
bool PeerConnections::IsOlderOffer(const std::string& peerId, const SdpPayload& offer) const
{
    const auto link = FindLink(peerId);
    const auto current = m_offerSentMs.find(peerId);
    return offer.sentMs != 0 && link && !PeerLink::IsFinished(link->GetState()) && current != m_offerSentMs.end() &&
           current->second > offer.sentMs;
}

void PeerConnections::SendSdp(const SdpPayload& payload)
{
    const auto local = m_path.IsLocal(payload.to);
    const auto requestId = m_path.Send(payload.to, signaling::Write(payload));
    Log::Debug(LogCategory::Remote, "{} to {} (session {}) through {}{}", payload.kind, payload.to.substr(0, 8),
        payload.sessionId, local ? "the local network" : "the service",
        requestId && !requestId->empty() ? " as request " + *requestId : std::string());
    if (!requestId)
    {
        Log::Warning(LogCategory::Remote, "can't send the {}: signaling isn't connected", payload.kind);
        return;
    }
    // Local signaling has no "offline" error: the link's timeout covers it.
    if (requestId->empty())
    {
        return;
    }

    if (m_signalTargets.size() >= kMaxTrackedSignals)
    {
        m_signalTargets.erase(m_signalTargets.begin());
    }
    m_signalTargets[*requestId] = payload.to;
}

void PeerConnections::OnLinkChanged(const std::string& peerId)
{
    const auto link = FindLink(peerId);
    if (!link)
    {
        return;
    }

    const auto state = link->GetState();
    auto& retry = m_retries[peerId];
    if (state == PeerLink::State::Ready)
    {
        retry.backoff = kFirstBackoff;
        retry.failureLogged = false;
        retry.lastLink = "disconnected";
        if (m_up.insert(peerId).second && m_callbacks.onLinkUp)
        {
            m_callbacks.onLinkUp(peerId, link->Transport());
        }
    }
    else if (PeerLink::IsFinished(state))
    {
        NoteLinkDown(peerId);
        // Closing a link may call back into here: handle it after.
        m_thread.Post([this, peerId, state] { OnLinkFinished(peerId, state); });
    }
    m_callbacks.onChanged();
}

void PeerConnections::OnLinkFinished(const std::string& peerId, PeerLink::State state)
{
    const auto found = m_retries.find(peerId);
    if (found == m_retries.end())
    {
        return;  // Forgotten meanwhile.
    }
    auto& retry = found->second;
    retry.lastLink = PeerLink::ToString(state);

    // A dropped link (Closed) raises no notice: it's retried, and the
    // apps show the source's state in their Libraries list and Now Playing
    // bar.
    if (state == PeerLink::State::Failed)
    {
        NoteFailure(peerId, retry);
    }

    ScheduleRetry(peerId);
    m_callbacks.onChanged();
}

// Logged once per run of failures, not at every retry. No notice: the
// retries go on by themselves, and the peer's status shows the link.
void PeerConnections::NoteFailure(const std::string& peerId, Retry& retry)
{
    if (!retry.failureLogged)
    {
        retry.failureLogged = true;
        Log::Warning(LogCategory::Remote, "can't reach {} directly; retrying", peerId.substr(0, 8));
    }
}

void PeerConnections::ScheduleRetry(const std::string& peerId)
{
    auto& retry = m_retries[peerId];
    if (!retry.wanted || retry.timer != 0)
    {
        return;
    }

    Log::Info(LogCategory::Remote, "retrying {} in {} s", peerId.substr(0, 8), retry.backoff.count());
    retry.timer = m_thread.PostAfter(retry.backoff, [this, peerId] {
        auto& current = m_retries[peerId];
        current.timer = 0;
        if (current.wanted && m_path.CanReach(peerId))
        {
            Connect(peerId);
        }
    });
    retry.backoff = std::min(retry.backoff * 2, MaxBackoff());
}

// Taken out of m_links first: a link closed on purpose isn't reported as
// lost or retried.
void PeerConnections::CloseLink(const std::string& peerId)
{
    const auto found = m_links.find(peerId);
    if (found == m_links.end())
    {
        return;
    }
    const auto link = found->second;
    m_links.erase(found);
    link->Close();
    NoteLinkDown(peerId);
}

void PeerConnections::NoteLinkDown(const std::string& peerId)
{
    if (m_up.erase(peerId) > 0 && m_callbacks.onLinkDown)
    {
        m_callbacks.onLinkDown(peerId);
    }
}

std::shared_ptr<PeerLink> PeerConnections::FindLink(const std::string& peerId) const
{
    const auto found = m_links.find(peerId);
    return found != m_links.end() ? found->second : nullptr;
}

bool PeerConnections::IsNewSession(const std::string& sessionId)
{
    return m_seenSessions.insert(sessionId).second;
}

}  // namespace mango::remote
