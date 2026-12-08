#include "LocalNetwork.hpp"

#include <algorithm>
#include <format>

#include "../../configuration/Settings.hpp"
#include "../../log/Log.hpp"
#include "../../platform/Platform.hpp"
#include "../signaling/SignalingMessages.hpp"
#include "LocalMessages.hpp"
#include "network/NetworkUtils.hpp"

namespace mango::remote
{

namespace
{

std::string ShortId(const std::string& deviceId) { return deviceId.substr(0, 8); }

// Local signaling starts here and goes up to the first free port: the same
// one each start, so other Mangos' cached announcement of this one stays
// right. "remoteLocalPort" in settings.json overrides it.
constexpr auto kLocalPortKey = "remoteLocalPort";
constexpr int kDefaultLocalPort = 8180;
// How many ports from there local signaling tries before the system picks.
constexpr auto kLocalPortAttemptsKey = "remoteLocalPortAttempts";
constexpr int kDefaultLocalPortAttempts = 10;
constexpr int kMaxLocalPortAttempts = 100;

std::string Endpoint(const NearbyMango& device) { return std::format("{}:{}", device.address, device.announced.port); }

std::string StageName(LanPairing::Stage stage)
{
    switch (stage)
    {
        case LanPairing::Stage::WaitingForKeys:
        case LanPairing::Stage::WaitingForReveal: return "waiting";
        case LanPairing::Stage::Comparing: return "comparing";
        case LanPairing::Stage::WaitingForOther: return "waitingForOther";
        case LanPairing::Stage::Paired: return "paired";
        case LanPairing::Stage::Failed: return "failed";
    }
    return "idle";
}

}  // namespace

LocalNetwork::LocalNetwork(SessionThread& thread, const DeviceIdentity& identity, Options options, Callbacks callbacks)
    : m_thread(thread),
      m_identity(identity),
      m_options(std::move(options)),
      m_callbacks(std::move(callbacks)),
      m_server(thread,
          LocalSignalingServer::Callbacks{
              .onMessage =
                  [this](LocalSignalingServer::ConnectionId connection, const std::string& type,
                      const std::string& text) { return OnMessage(connection, type, text); },
              .onClosed = [this](LocalSignalingServer::ConnectionId connection) { OnServerClosed(connection); },
          })
{
}

LocalNetwork::~LocalNetwork() { Stop(); }

std::string LocalNetwork::ThisKind()
{
    switch (ThisPlatform())
    {
        case Platform::AppleTv: return "tv";
        case Platform::Iphone: return "phone";
        case Platform::Mac: return "mac";
        case Platform::Windows: return "pc";
        case Platform::Linux: return "linux";
    }
    return "linux";
}

// ---- Running ------------------------------------------------------------------

void LocalNetwork::Start(const std::string& deviceName, const std::string& role, const std::string& kind)
{
    if (m_wanted)
    {
        return;
    }
    m_wanted = true;
    m_deviceName = deviceName;
    m_role = role;
    m_kind = kind;

    StartListening();
    WatchNetwork();
}

void LocalNetwork::Stop()
{
    m_wanted = false;
    m_thread.Cancel(std::exchange(m_networkTimer, 0));
    StopListening();
}

void LocalNetwork::StartListening()
{
    if (m_running)
    {
        return;
    }

    const auto bindAddress = m_options.bindAddress.empty() ? NetworkUtils::GetLanIPAddress() : m_options.bindAddress;
    m_listenAddress = bindAddress;
    const auto attempts = std::clamp(Settings::GetIntSetting(kLocalPortAttemptsKey).value_or(kDefaultLocalPortAttempts),
        1, kMaxLocalPortAttempts);
    // 0 when all are taken: the system picks.
    const auto port =
        static_cast<std::uint16_t>(NetworkUtils::FindAvailablePort(kLocalPortKey, kDefaultLocalPort, attempts));
    if (bindAddress.empty() || !m_server.Start(bindAddress, port))
    {
        Log::Info(LogCategory::Remote, "local: no network to listen on");
        return;
    }
    m_running = true;

    m_announcer = m_options.makeAnnouncer ? m_options.makeAnnouncer() : LocalAnnouncer::Create();
    m_browser = m_options.makeBrowser ? m_options.makeBrowser() : LocalBrowser::Create();
    Announce();
    m_browser->Start([this, alive = std::weak_ptr(m_lifetime)](const std::vector<NearbyMango>& devices) {
        m_thread.Post([this, alive, devices] {
            if (!alive.expired() && m_running)
            {
                OnBrowsed(devices);
            }
        });
    });
}

void LocalNetwork::StopListening()
{
    if (!m_running)
    {
        return;
    }
    m_running = false;
    if (m_pairing)
    {
        m_pairing->Cancel("cancelled");
        FlushPairing();
    }
    EndPairing();

    if (m_browser)
    {
        m_browser->Stop();
    }
    if (m_announcer)
    {
        m_announcer->Stop();
    }
    m_browser.reset();
    m_announcer.reset();
    m_announced.reset();
    m_clients.clear();
    m_inbound.clear();
    m_server.Stop();
    m_nearby.clear();
    m_callbacks.onNearbyChanged({});
    m_callbacks.onChanged();
}

void LocalNetwork::WatchNetwork()
{
    if (!m_options.bindAddress.empty())
    {
        return;
    }
    m_networkTimer = m_thread.PostAfter(kNetworkCheckInterval, [this, alive = std::weak_ptr(m_lifetime)] {
        if (alive.expired())
        {
            return;
        }
        m_networkTimer = 0;
        if (m_wanted)
        {
            CheckNetwork();
            WatchNetwork();
        }
    });
}

// Another LAN address (another network, a cable plugged in) leaves local
// signaling listening on the old one and the announcement naming it: start
// over on the new one. Links on this network close with it.
void LocalNetwork::CheckNetwork()
{
    const auto address = NetworkUtils::GetLanIPAddress();
    if (address == m_listenAddress)
    {
        return;
    }
    Log::Info(LogCategory::Remote, "local: LAN address {} -> {}, starting over",
        m_listenAddress.empty() ? "none" : m_listenAddress, address.empty() ? "none" : address);
    StopListening();
    StartListening();
}

void LocalNetwork::SetDeviceName(const std::string& name)
{
    m_deviceName = name;
    Announce();
}

// The name only while someone pairs: a café's network doesn't learn it.
bool LocalNetwork::ShouldNameItself() const
{
    if (m_pairingOpen)
    {
        return true;
    }
    return std::ranges::any_of(m_nearby, [](const auto& item) { return item.second.announced.pairingOpen; });
}

void LocalNetwork::Announce()
{
    if (!m_running || !m_announcer)
    {
        return;
    }
    LocalAnnouncement announcement{.deviceId = m_identity.DeviceId(),
        .version = LocalAnnouncement::kVersion,
        .role = m_role,
        .kind = m_kind,
        .name = ShouldNameItself() ? m_deviceName : std::string(),
        .pairingOpen = m_pairingOpen,
        .port = m_server.Port()};
    if (m_announced == announcement)
    {
        return;
    }
    m_announced = announcement;
    m_announcer->Announce(announcement);
}

void LocalNetwork::OnBrowsed(const std::vector<NearbyMango>& devices)
{
    std::map<std::string, NearbyMango> nearby;
    for (const auto& device : devices)
    {
        if (device.announced.deviceId != m_identity.DeviceId())
        {
            nearby.emplace(device.announced.deviceId, device);
        }
    }

    auto appeared = ForgetStaleUnreachable(nearby);
    for (const auto& [id, device] : nearby)
    {
        if (!m_nearby.contains(id))
        {
            appeared.push_back(id);
        }
    }
    // A device that moved or went away gets a new client next time.
    std::erase_if(m_clients, [&](const auto& item) {
        const auto found = nearby.find(item.first);
        return found == nearby.end() || item.second->IsClosed();
    });

    m_nearby = std::move(nearby);
    std::set<std::string> ids;
    for (const auto& [id, device] : m_nearby)
    {
        ids.insert(id);
    }
    m_callbacks.onNearbyChanged(ids);
    Announce();
    m_callbacks.onChanged();
    for (const auto& id : appeared)
    {
        Log::Info(LogCategory::Remote, "local: {} is on this network", ShortId(id));
        m_callbacks.onPeerSeen(id);
    }
}

// ---- Signals ------------------------------------------------------------------

// A peer whose connection to this one is open counts too: at its launch
// it reaches this one before its announcement does, and its signals' replies
// go back on that connection.
bool LocalNetwork::IsNearby(const std::string& deviceId) const
{
    if (!m_running)
    {
        return false;
    }
    if (m_inbound.contains(deviceId))
    {
        return true;
    }
    const auto device = m_nearby.find(deviceId);
    return device != m_nearby.end() && !IsUnreachable(deviceId, device->second);
}

bool LocalNetwork::IsUnreachable(const std::string& peerId, const NearbyMango& device) const
{
    const auto found = m_unreachable.find(peerId);
    return found != m_unreachable.end() && found->second == Endpoint(device);
}

std::vector<std::string> LocalNetwork::ForgetStaleUnreachable(const std::map<std::string, NearbyMango>& nearby)
{
    std::vector<std::string> moved;
    std::erase_if(m_unreachable, [&](const auto& item) {
        const auto device = nearby.find(item.first);
        if (device == nearby.end())
        {
            return true;
        }
        if (Endpoint(device->second) == item.second)
        {
            return false;
        }
        moved.push_back(item.first);
        return true;
    });
    return moved;
}

bool LocalNetwork::SendSignal(const std::string& peerId, const std::string& payload)
{
    LocalSignal signal;
    signal.from = m_identity.DeviceId();
    signal.to = peerId;
    signal.payload.str = payload;
    return SendTo(peerId, signaling::Write(signal));
}

bool LocalNetwork::OnMessage(std::optional<LocalSignalingServer::ConnectionId> connection, const std::string& type,
    const std::string& text)
{
    if (type == "signal")
    {
        return OnSignal(connection, text);
    }
    if (type == "lanPair")
    {
        return OnPairMessage(connection, text);
    }
    return false;
}

// Its from is only a claim here: the router's checks (the signature with
// the key saved at pairing) decide, as for the service's.
bool LocalNetwork::OnSignal(std::optional<LocalSignalingServer::ConnectionId> connection, const std::string& text)
{
    const auto signal = signaling::Read<LocalSignal>(text);
    if (!signal || signal->to != m_identity.DeviceId() || signal->from.empty())
    {
        return false;
    }
    if (connection)
    {
        m_inbound[signal->from] = *connection;
    }
    m_callbacks.onSignal(text);
    return true;
}

void LocalNetwork::OnServerClosed(LocalSignalingServer::ConnectionId connection)
{
    std::erase_if(m_inbound, [connection](const auto& item) { return item.second == connection; });
}

bool LocalNetwork::SendTo(const std::string& peerId, const std::string& text)
{
    if (!m_running)
    {
        return false;
    }
    // The connection the peer opened is known to work: an answer goes back
    // on it.
    if (const auto inbound = m_inbound.find(peerId); inbound != m_inbound.end() && m_server.Send(inbound->second, text))
    {
        return true;
    }
    auto* client = ClientFor(peerId);
    return client && client->Send(text);
}

LocalSignalingClient* LocalNetwork::ClientFor(const std::string& peerId)
{
    if (const auto found = m_clients.find(peerId); found != m_clients.end() && !found->second->IsClosed())
    {
        return found->second.get();
    }
    const auto device = m_nearby.find(peerId);
    if (device == m_nearby.end())
    {
        return nullptr;
    }

    const auto url = std::format("ws://{}:{}/", device->second.address, device->second.announced.port);
    auto client = std::make_unique<LocalSignalingClient>(m_thread, url,
        LocalSignalingClient::Callbacks{
            .onMessage = [this](const std::string& type,
                             const std::string& text) { OnMessage(std::nullopt, type, text); },
            .onClosed = [this, peerId] { OnClientClosed(peerId); },
            .onUndelivered = [this, peerId](std::vector<std::string> texts) { OnUndelivered(peerId, texts); },
        });
    auto* raw = client.get();
    m_clients[peerId] = std::move(client);
    raw->Open();
    return raw;
}

// The peer's server didn't answer on the address it announced (it moved,
// restarted, or something blocks it): its signals go another way.
void LocalNetwork::OnUndelivered(const std::string& peerId, const std::vector<std::string>& texts)
{
    if (const auto device = m_nearby.find(peerId); device != m_nearby.end())
    {
        m_unreachable[peerId] = Endpoint(device->second);
        Log::Info(LogCategory::Remote, "local: {} doesn't answer at {}", ShortId(peerId), Endpoint(device->second));
    }
    for (const auto& text : texts)
    {
        if (const auto signal = signaling::Read<LocalSignal>(text); signal && signal->type == "signal")
        {
            m_callbacks.onUndelivered(peerId, signal->payload.str);
        }
    }
}

// A request that never got through: the peer's server isn't reachable.
void LocalNetwork::OnClientClosed(const std::string& peerId)
{
    if (m_pairing && !m_pairingDone && m_pairing->PeerId() == peerId &&
        m_pairing->GetStage() == LanPairing::Stage::WaitingForKeys)
    {
        m_pairing->Cancel("unreachable");
        (void)m_pairing->TakeOutgoing();
        AfterPairingStep();
    }
}

// ---- Pairing ------------------------------------------------------------------

void LocalNetwork::OpenPairing()
{
    m_pairingOpen = true;
    Announce();
    m_callbacks.onChanged();
}

void LocalNetwork::ClosePairing()
{
    m_pairingOpen = false;
    if (m_pairing)
    {
        m_pairing->Cancel("cancelled");
        FlushPairing();
    }
    EndPairing();
    m_pairingDone = false;
    m_pairingError.clear();
    Announce();
    m_callbacks.onChanged();
}

bool LocalNetwork::Pair(const std::string& peerId, const std::string& direction)
{
    if (!m_running || !m_nearby.contains(peerId) || m_throttle.IsPaused(PairingThrottle::Clock::now()) ||
        (m_pairing && m_pairing->GetStage() != LanPairing::Stage::Failed &&
            m_pairing->GetStage() != LanPairing::Stage::Paired))
    {
        return false;
    }

    m_pairingDone = false;
    m_pairingError.clear();
    m_pairing = LanPairing::Pick(
        {.deviceId = m_identity.DeviceId(), .publicKey = m_identity.PublicKey(), .name = m_deviceName, .kind = m_kind},
        peerId, direction);
    Log::Info(LogCategory::Remote, "local: pairing with {} ({})", ShortId(peerId), direction);
    SchedulePairingTimeout();
    FlushPairing();
    AfterPairingStep();
    return m_pairing->GetStage() != LanPairing::Stage::Failed;
}

void LocalNetwork::ConfirmPairing(bool accept)
{
    if (!m_pairing)
    {
        return;
    }
    m_pairing->Confirm(accept);
    FlushPairing();
    AfterPairingStep();
}

bool LocalNetwork::OnPairMessage(std::optional<LocalSignalingServer::ConnectionId> connection, const std::string& text)
{
    const auto message = signaling::Read<LanPairMessage>(text);
    if (!message || message->to != m_identity.DeviceId() || message->from.empty())
    {
        return false;
    }
    if (connection)
    {
        m_inbound[message->from] = *connection;
    }

    if (message->step == "request")
    {
        return OnPairRequest(*message);
    }
    if (!m_pairing || m_pairing->SessionId() != message->sessionId)
    {
        return false;
    }
    m_pairing->Handle(*message);
    FlushPairing();
    AfterPairingStep();
    return true;
}

// Only while Nearby devices is open here: nobody can pop up pairing sheets.
bool LocalNetwork::OnPairRequest(const LanPairMessage& request)
{
    const bool busy = m_pairing && m_pairing->GetStage() != LanPairing::Stage::Failed &&
                      m_pairing->GetStage() != LanPairing::Stage::Paired;
    if (!m_pairingOpen || busy || m_throttle.IsPaused(PairingThrottle::Clock::now()))
    {
        Log::Info(LogCategory::Remote, "local: refused a pairing request from {}: {}", ShortId(request.from),
            !m_pairingOpen ? "Nearby devices isn't open" : (busy ? "busy" : "too many failed pairings"));
        Refuse(request);
        return false;
    }

    auto pairing = LanPairing::Answer(
        {.deviceId = m_identity.DeviceId(), .publicKey = m_identity.PublicKey(), .name = m_deviceName, .kind = m_kind},
        request);
    if (!pairing)
    {
        return false;
    }
    m_pairing = std::move(pairing);
    m_pairingDone = false;
    m_pairingError.clear();
    Log::Info(LogCategory::Remote, "local: {} asks to pair", ShortId(request.from));
    SchedulePairingTimeout();
    FlushPairing();
    m_callbacks.onChanged();
    return true;
}

void LocalNetwork::Refuse(const LanPairMessage& request)
{
    LanPairMessage cancel;
    cancel.step = "cancel";
    cancel.sessionId = request.sessionId;
    cancel.from = m_identity.DeviceId();
    cancel.to = request.from;
    SendTo(request.from, signaling::Write(cancel));
}

void LocalNetwork::FlushPairing()
{
    if (!m_pairing)
    {
        return;
    }
    for (const auto& message : m_pairing->TakeOutgoing())
    {
        if (!SendTo(m_pairing->PeerId(), signaling::Write(message)) && message.step != "cancel")
        {
            m_pairing->Cancel("unreachable");
            (void)m_pairing->TakeOutgoing();
        }
    }
}

void LocalNetwork::AfterPairingStep()
{
    if (!m_pairing)
    {
        return;
    }
    const auto stage = m_pairing->GetStage();
    if (stage == LanPairing::Stage::Paired && !m_pairingDone)
    {
        m_pairingDone = true;
        m_thread.Cancel(std::exchange(m_pairingTimer, 0));
        Log::Info(LogCategory::Remote, "local: paired with {} \"{}\"", ShortId(m_pairing->PeerId()),
            m_pairing->PeerInfo().name);
        m_callbacks.onPaired(*m_pairing);
    }
    else if (stage == LanPairing::Stage::Failed && !m_pairingDone)
    {
        m_pairingDone = true;
        m_thread.Cancel(std::exchange(m_pairingTimer, 0));
        m_pairingError = m_pairing->Error();
        m_throttle.NoteFailure(PairingThrottle::Clock::now());
        Log::Info(LogCategory::Remote, "local: pairing with {} failed: {}", ShortId(m_pairing->PeerId()),
            m_pairingError);
        m_callbacks.onPairingFailed(m_pairingError);
    }
    m_callbacks.onChanged();
}

void LocalNetwork::SchedulePairingTimeout()
{
    m_thread.Cancel(std::exchange(m_pairingTimer, 0));
    m_pairingTimer = m_thread.PostAfter(kPairingTimeout, [this, alive = std::weak_ptr(m_lifetime)] {
        if (alive.expired())
        {
            return;
        }
        m_pairingTimer = 0;
        if (m_pairing && !m_pairingDone)
        {
            m_pairing->Cancel("timeout");
            FlushPairing();
            AfterPairingStep();
        }
    });
}

void LocalNetwork::EndPairing()
{
    m_thread.Cancel(std::exchange(m_pairingTimer, 0));
    m_pairing.reset();
}

// ---- State --------------------------------------------------------------------

std::vector<RemoteNearbyDevice> LocalNetwork::Devices() const
{
    std::vector<RemoteNearbyDevice> devices;
    for (const auto& [id, device] : m_nearby)
    {
        devices.push_back({.deviceId = id,
            .name = device.announced.name,
            .kind = device.announced.kind,
            .role = device.announced.role,
            .paired = m_callbacks.pairedAs ? m_callbacks.pairedAs(id) : std::string(),
            .pairingOpen = device.announced.pairingOpen});
    }
    return devices;
}

RemoteLanPairingState LocalNetwork::PairingState() const
{
    RemoteLanPairingState state;
    if (!m_pairing)
    {
        return state;
    }
    state.stage = StageName(m_pairing->GetStage());
    state.peerId = m_pairing->PeerId();
    state.peerName = m_pairing->PeerInfo().name;
    if (state.peerName.empty())
    {
        if (const auto found = m_nearby.find(state.peerId); found != m_nearby.end())
        {
            state.peerName = found->second.announced.name;
        }
    }
    state.code = m_pairing->Code();
    state.isHost = m_pairing->IsHost();
    state.startedHere = m_pairing->IsPicker();
    state.error = m_pairingError.empty() ? m_pairing->Error() : m_pairingError;
    return state;
}

}  // namespace mango::remote
