#include "RemoteCore.hpp"

#include <future>

#include <glaze/glaze.hpp>

#include "../configuration/Settings.hpp"
#include "../file/File.hpp"
#include "../log/Log.hpp"
#include "../platform/HostName.hpp"
#include "link/HelloMessage.hpp"

namespace mango::remote
{

namespace
{

constexpr auto kModeKey = "remoteStreamingMode";
// Read once, when kModeKey isn't set yet; never written.
constexpr auto kLegacyEnabledKey = "remoteStreamingEnabled";
constexpr auto kDeviceNameKey = "remoteDeviceName";
constexpr auto kSignalingUrlKey = "remoteSignalingUrl";
constexpr auto kAllowedKey = "remoteStreamingAllowed";

std::filesystem::path RemoteFolder(const RemoteOptions& options)
{
    return options.folder.empty() ? File::getApplicationDataPath() / "remote" : options.folder;
}

#ifndef MANGO_SIGNALING_URL
#define MANGO_SIGNALING_URL ""
#endif

// The build's default service (-DMANGO_SIGNALING_URL in CMake); may be empty.
constexpr auto kBuildSignalingUrl = MANGO_SIGNALING_URL;

// The options' URL, else settings.json's, else the build's. Empty: none
// configured. Without settings (tests) only the options' counts.
std::string SignalingUrl(const RemoteOptions& options)
{
    if (!options.signalingUrl.empty() || !options.useSettings)
    {
        return options.signalingUrl;
    }
    const auto configured = Settings::GetStringSetting(kSignalingUrlKey).value_or("");
    return configured.empty() ? kBuildSignalingUrl : configured;
}

std::string SignalingState(const SignalingClient* signaling)
{
    if (!signaling)
    {
        return "off";
    }
    switch (signaling->GetState())
    {
        case SignalingClient::State::Ready: return "ready";
        case SignalingClient::State::Connecting: return "connecting";
        case SignalingClient::State::Stopped: break;
    }
    return "off";
}

RemoteNotice PairedNotice(const std::string& peerName)
{
    RemoteNotice notice;
    notice.code = "paired";
    notice.peer = peerName;
    return notice;
}

}  // namespace

// The engine's version until the app sets its own (the CLI never does).
RemoteCore::RemoteCore(RemoteOptions options)
    : m_options(std::move(options)),
      m_host(m_thread, HostCallbacks()),
      m_client(m_thread, RemoteFolder(m_options) / "covers", ClientCallbacks()),
      m_router(m_host, m_client),
      m_appVersion(MANGO_ENGINE_VERSION)
{
    m_stateJson = glz::write_json(RemoteState{}).value_or("{}");
}

RemoteCore::~RemoteCore() { Shutdown(); }

// Waits for the load (a small file, or making a key), so the state has
// this device's id and name once Start returns.
void RemoteCore::Start()
{
    if (m_shutDown)
    {
        return;
    }

    std::promise<void> loaded;
    Post([this, &loaded] {
        if (!m_started)
        {
            m_started = true;
            Load();
            Publish();
        }
        loaded.set_value();
    });
    loaded.get_future().wait();
}

// Everything libdatachannel holds is closed and destroyed on the thread,
// before the thread itself stops.
void RemoteCore::Shutdown()
{
    if (m_shutDown)
    {
        return;
    }
    m_shutDown = true;

    std::promise<void> done;
    m_thread.Post([this, &done] {
        m_local.reset();
        m_host.Shutdown();
        m_client.Shutdown();
        m_signaling.reset();
        done.set_value();
    });
    done.get_future().wait();
    m_thread.Stop();
}

void RemoteCore::SetChangedHandler(std::function<void()> handler)
{
    std::lock_guard lock(m_stateMutex);
    m_handler = std::move(handler);
}

void RemoteCore::SetNoticeHandler(std::function<void(const RemoteNotice&)> handler)
{
    std::lock_guard lock(m_stateMutex);
    m_noticeHandler = std::move(handler);
}

std::string RemoteCore::GetStateJson() const
{
    std::lock_guard lock(m_stateMutex);
    return m_stateJson;
}

// ---- Shared settings ----------------------------------------------------------

void RemoteCore::SetAppVersion(const std::string& version)
{
    Post([this, version] {
        m_appVersion = version;
        m_host.SetAppVersion(version);
        m_client.SetAppVersion(version);
    });
}

// The only way the mode changes after Start: the user's choice.
void RemoteCore::SetMode(RemoteMode mode)
{
    Post([this, mode] {
        if (m_options.useSettings)
        {
            Settings::SetStringSetting(kModeKey, std::string(RemoteModeName(mode)));
        }
        ApplyMode(mode);
        Publish();
    });
}

void RemoteCore::SetStreamingAllowed(bool allowed)
{
    Post([this, allowed] {
        ApplyStreamingAllowed(allowed);
        Publish();
    });
}

void RemoteCore::SetDeviceName(const std::string& name)
{
    Post([this, name] {
        m_deviceName = name.empty() ? HostName() : name;
        if (m_options.useSettings)
        {
            Settings::SetStringSetting(kDeviceNameKey, name.empty() ? std::nullopt : std::optional(name));
        }
        m_host.SetDeviceName(m_deviceName);
        m_client.SetDeviceName(m_deviceName);
        if (m_local)
        {
            m_local->SetDeviceName(m_deviceName);
        }
        Publish();
    });
}

// ---- Host ---------------------------------------------------------------------

void RemoteCore::OpenInvite()
{
    Post([this] {
        if (CanPairByLink())
        {
            m_host.OpenInvite();
        }
    });
}

void RemoteCore::CancelHostPairing()
{
    Post([this] { m_host.CancelPairing(); });
}

void RemoteCore::RemoveClient(const std::string& deviceId)
{
    Post([this, deviceId] { m_host.Remove(deviceId); });
}

void RemoteCore::PingClient(const std::string& deviceId)
{
    Post([this, deviceId] { m_host.Ping(deviceId); });
}

// ---- Client -------------------------------------------------------------------

bool RemoteCore::JoinInvite(const std::string& link)
{
    if (!PairingProof::ParseLink(link))
    {
        return false;
    }

    Post([this, link] {
        if (CanPairByLink())
        {
            m_client.JoinInvite(link);
        }
    });
    return true;
}

void RemoteCore::CancelClientPairing()
{
    Post([this] { m_client.CancelPairing(); });
}

void RemoteCore::ConnectSource(const std::string& deviceId)
{
    Post([this, deviceId] { m_client.Connect(deviceId); });
}

void RemoteCore::DisconnectSource(const std::string& deviceId)
{
    Post([this, deviceId] { m_client.Disconnect(deviceId); });
}

void RemoteCore::RemoveSource(const std::string& deviceId)
{
    Post([this, deviceId] { m_client.Remove(deviceId); });
}

void RemoteCore::PingSource(const std::string& deviceId)
{
    Post([this, deviceId] { m_client.Ping(deviceId); });
}

void RemoteCore::RefreshLibrary(const std::string& deviceId)
{
    Post([this, deviceId] { m_client.RefreshLibrary(deviceId); });
}

void RemoteCore::SetPushAllowed(const std::string& deviceId, bool allowed)
{
    Post([this, deviceId, allowed] { m_client.SetPushAllowed(deviceId, allowed); });
}

// ---- Pairing on the local network -----------------------------------------------

// Doesn't turn remote on: the list is open whenever Settings ▸ Remote is.
void RemoteCore::OpenNearbyPairing()
{
    Post([this] {
        if (m_local)
        {
            m_local->OpenPairing();
        }
    });
}

void RemoteCore::CloseNearbyPairing()
{
    Post([this] {
        if (m_local)
        {
            m_local->ClosePairing();
        }
    });
}

void RemoteCore::PairNearby(const std::string& deviceId, const std::string& direction)
{
    Post([this, deviceId, direction] {
        if (m_local && !m_local->Pair(deviceId, direction))
        {
            Log::Info(LogCategory::Remote, "local: can't pair with {} now", deviceId.substr(0, 8));
            Publish();
        }
    });
}

void RemoteCore::ConfirmNearbyPairing(bool accept)
{
    Post([this, accept] {
        if (m_local)
        {
            m_local->ConfirmPairing(accept);
        }
    });
}

// Saved to the same lists as an invite's pairing: everything after it
// (libraries, forwarding, playback, the service when away) is the same.
void RemoteCore::OnLanPaired(const LanPairing& pairing)
{
    const auto& peer = pairing.PeerInfo();
    PairedPeer paired{.deviceId = peer.deviceId,
        .publicKey = peer.publicKey,
        .name = peer.name.empty() ? peer.deviceId.substr(0, 8) : peer.name,
        .pairedAtUnixSeconds =
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
                .count()};
    if (pairing.IsHost())
    {
        m_host.AddPaired(std::move(paired));
    }
    else
    {
        m_client.AddPaired(std::move(paired));
    }
}

std::string RemoteCore::PairedAs(const std::string& deviceId) const
{
    const bool client = m_host.Has(deviceId);
    const bool source = m_client.Has(deviceId);
    return client && source ? "both" : (client ? "client" : (source ? "source" : ""));
}

// ---- Setup --------------------------------------------------------------------

void RemoteCore::Load()
{
    m_identity = DeviceIdentity::LoadOrCreate(RemoteFolder(m_options) / "identity.json");
    if (!m_identity)
    {
        return;
    }

    if (m_options.useSettings)
    {
        m_deviceName = Settings::GetStringSetting(kDeviceNameKey).value_or("");
        m_mode = RemoteModeFromSettings(Settings::GetStringSetting(kModeKey), Settings::GetBoolSetting(kLegacyEnabledKey));
        m_streamingAllowed = Settings::GetBoolSetting(kAllowedKey).value_or(true);
    }
    if (m_deviceName.empty())
    {
        m_deviceName = HostName();
    }

    CreateSignaling();
    CreateLocalNetwork();
    LoadModules();
    Log::Info(LogCategory::Remote, "device {} \"{}\", {} clients, {} sources", m_identity->DeviceId(), m_deviceName,
        m_host.Count(), m_client.Count());
    ApplyMode(m_mode);
}

// The one socket: the service closes a second one for the same device.
void RemoteCore::CreateSignaling()
{
    m_signaling = std::make_unique<SignalingClient>(*m_identity, m_thread, SignalingUrl(m_options),
        SignalingClient::Handlers{
            .onReady = [this] {
                m_router.OnReady();
                Publish();
            },
            .onDisconnected = [this] {
                m_router.OnLost();
                Publish();
            },
            .onMessage = [this](const std::string& type, const std::string& text) { m_router.OnMessage(type, text); },
        });
    m_path = std::make_unique<SignalPath>(SignalPath::ServiceOf(*m_signaling));
}

void RemoteCore::CreateLocalNetwork()
{
    if (!m_options.localNetwork)
    {
        return;
    }
    m_local = std::make_unique<LocalNetwork>(m_thread, *m_identity,
        LocalNetwork::Options{.makeAnnouncer = m_options.makeLocalAnnouncer,
            .makeBrowser = m_options.makeLocalBrowser,
            .bindAddress = m_options.localBindAddress},
        LocalCallbacks());
    m_path->SetLocal({.isNearby = [this](const std::string& peerId) { return m_local && m_local->IsNearby(peerId); },
        .send = [this](const std::string& peerId,
                    const std::string& payload) { return m_local && m_local->SendSignal(peerId, payload); }});
}

LocalNetwork::Callbacks RemoteCore::LocalCallbacks()
{
    return {
        .onSignal =
            [this](const std::string& text) {
                Log::Debug(LogCategory::Remote, "signal through the local network");
                m_router.OnMessage("signal", text);
            },
        .onUndelivered = [this](const std::string& peerId,
                             const std::string& payload) { m_router.OnUndelivered(peerId, payload); },
        .onChanged = [this] { Publish(); },
        .onNearbyChanged =
            [this](const std::set<std::string>& deviceIds) {
                std::lock_guard lock(m_nearbyMutex);
                m_nearbyIds = deviceIds;
            },
        .onPeerSeen = [this](const std::string& deviceId) { m_client.OnPeerNearby(deviceId); },
        .onPaired = [this](const LanPairing& pairing) { OnLanPaired(pairing); },
        .onPairingFailed =
            [this](const std::string& reason) {
                // One reason for a mismatch and a cancel: the user can't
                // tell them apart, and shouldn't need to.
                RemoteNotice notice;
                notice.code = "pairingFailed";
                notice.reason = reason == "timeout" ? "timeout" : (reason == "unreachable" ? "lanUnreachable" : "lanCancelled");
                ShowNotice(std::move(notice));
            },
        .pairedAs = [this](const std::string& deviceId) { return PairedAs(deviceId); },
    };
}

// A desktop shares a library and plays others'.
void RemoteCore::StartLocalNetwork()
{
    if (m_local)
    {
        m_local->Start(m_deviceName, "source,client", LocalNetwork::ThisKind());
    }
}

void RemoteCore::LoadModules()
{
    const auto folder = RemoteFolder(m_options);
    m_host.Load({.identity = *m_identity,
                    .signaling = *m_signaling,
                    .path = *m_path,
                    .storePath = folder / "clients.json",
                    .deviceName = m_deviceName,
                    .appVersion = m_appVersion},
        m_streamingAllowed);
    m_client.Load({.identity = *m_identity,
        .signaling = *m_signaling,
        .path = *m_path,
        .storePath = folder / "sources.json",
        .deviceName = m_deviceName,
        .appVersion = m_appVersion});
}

// Starting and stopping are each idempotent, so this works from any mode.
void RemoteCore::ApplyMode(RemoteMode mode)
{
    m_mode = mode;
    if (!m_signaling)
    {
        return;
    }

    Log::Info(LogCategory::Remote, "remote streaming: {}", RemoteModeName(mode));
    switch (mode)
    {
        case RemoteMode::Off: StopEverything(); break;
        case RemoteMode::Local:
            StopService();
            StartLocalNetwork();
            break;
        case RemoteMode::Everywhere:
            m_signaling->Start();
            StartLocalNetwork();
            break;
    }
}

void RemoteCore::StopEverything()
{
    m_host.CloseAll();
    m_client.CloseAll();
    m_signaling->Stop();
    if (m_local)
    {
        m_local->Stop();
    }
}

// Links on the local network stay; the ones through the service close.
void RemoteCore::StopService()
{
    m_host.CloseServiceLinks();
    m_client.CloseServiceLinks();
    m_signaling->Stop();
}

// Saved in settings.json; the clients' links close when it goes off.
void RemoteCore::ApplyStreamingAllowed(bool allowed)
{
    if (allowed == m_streamingAllowed)
    {
        return;
    }
    m_streamingAllowed = allowed;
    if (m_options.useSettings)
    {
        Settings::SetBoolSetting(kAllowedKey, allowed);
    }
    Log::Info(LogCategory::Remote, "remote streaming {}", allowed ? "allowed" : "not allowed");
    m_host.SetStreamingAllowed(allowed);
}

// Pairing by link needs the service, so only Everywhere has it. Asking in
// another mode (a stale UI) doesn't change the mode: it's refused, and the
// state is published again so the UI catches up.
bool RemoteCore::CanPairByLink()
{
    if (UsesService(m_mode))
    {
        return true;
    }
    Log::Info(LogCategory::Remote, "pairing by link needs remote streaming everywhere (it's {})", RemoteModeName(m_mode));
    Publish();
    return false;
}

// A new client means streaming to it is wanted.
void RemoteCore::OnHostPaired(const std::string& deviceId)
{
    ApplyStreamingAllowed(true);
    ShowNotice(PairedNotice(m_host.NameOf(deviceId)));
}

ModuleCallbacks RemoteCore::HostCallbacks()
{
    return {
        .onChanged = [this] { Publish(); },
        .onNotice = [this](RemoteNotice notice) { ShowNotice(std::move(notice)); },
        .onPaired = [this](const std::string& deviceId) { OnHostPaired(deviceId); },
    };
}

ModuleCallbacks RemoteCore::ClientCallbacks()
{
    return {
        .onChanged = [this] { Publish(); },
        .onNotice = [this](RemoteNotice notice) { ShowNotice(std::move(notice)); },
        .onPaired = [this](const std::string& deviceId) {
            ShowNotice(PairedNotice(m_client.NameOf(deviceId)));
        },
    };
}

// ---- State --------------------------------------------------------------------

void RemoteCore::ShowNotice(RemoteNotice notice)
{
    notice.noticeId = m_notice.noticeId + 1;
    m_notice = std::move(notice);
    Publish();

    std::function<void(const RemoteNotice&)> handler;
    {
        std::lock_guard lock(m_stateMutex);
        handler = m_noticeHandler;
    }
    if (handler)
    {
        handler(m_notice);
    }
}

void RemoteCore::Publish()
{
    auto json = glz::write_json(BuildState()).value_or("{}");

    std::function<void()> handler;
    {
        std::lock_guard lock(m_stateMutex);
        if (json == m_stateJson)
        {
            return;
        }
        m_stateJson = std::move(json);
        handler = m_handler;
    }

    if (handler)
    {
        handler();
    }
}

RemoteState RemoteCore::BuildState() const
{
    return {.mode = std::string(RemoteModeName(m_mode)),
        .streamingAllowed = m_streamingAllowed,
        .available = m_identity.has_value() || !m_started,
        .signaling = SignalingState(m_signaling.get()),
        .signalingConfigured = !m_signaling || m_signaling->HasUrl(),
        .deviceId = m_identity ? m_identity->DeviceId() : "",
        .deviceName = m_deviceName,
        .protocol = kProtocolVersion,
        .hostPairing = m_host.Pairing(),
        .clientPairing = m_client.Pairing(),
        .clients = WithNearbyLinks(m_host.Peers()),
        .sources = WithNearbyLinks(m_client.Peers()),
        .notice = m_notice,
        .nearbyOpen = m_local && m_local->IsPairingOpen(),
        .nearby = m_local ? m_local->Devices() : std::vector<RemoteNearbyDevice>{},
        .lanPairing = m_local ? m_local->PairingState() : RemoteLanPairingState{}};
}

// Local network only: a peer with no link that isn't seen here can't be
// reached, which isn't an error.
std::vector<RemotePeerState> RemoteCore::WithNearbyLinks(std::vector<RemotePeerState> peers) const
{
    if (m_mode != RemoteMode::Local)
    {
        return peers;
    }
    for (auto& peer : peers)
    {
        const bool known = peer.link == "connecting" || peer.link == "handshaking" || peer.link == "connected" ||
                           peer.link == "peerNeedsUpdate" || peer.link == "updateRequired";
        if (!known && !(m_local && m_local->IsNearby(peer.deviceId)))
        {
            peer.link = "notOnNetwork";
        }
    }
    return peers;
}

void RemoteCore::Post(std::function<void()> task)
{
    m_thread.Post(std::move(task));
}

bool RemoteCore::IsSeenNearby(const std::string& deviceId) const
{
    std::lock_guard lock(m_nearbyMutex);
    return m_nearbyIds.contains(deviceId);
}

}  // namespace mango::remote
