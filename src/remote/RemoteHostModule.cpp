#include "RemoteHostModule.hpp"

#include "../log/Log.hpp"
#include "forwarding/ForwardMessages.hpp"
#include "push/PushMessages.hpp"
#include "signaling/MessageHandlers.hpp"
#include "signaling/SignalingMessages.hpp"
#include "signaling/SignalingRouter.hpp"

namespace mango::remote
{

RemoteHostModule::RemoteHostModule(SessionThread& thread, ModuleCallbacks callbacks)
    : m_thread(thread),
      m_callbacks(std::move(callbacks)),
      m_source(thread, SourceCallbacks()),
      m_push(thread, PushSender::Callbacks{.send = [this](const std::string& peerId, const std::string& text) {
          return m_connections && m_connections->Send(peerId, text);
      }})
{
}

RemoteHostModule::~RemoteHostModule() = default;

void RemoteHostModule::SetHost(std::shared_ptr<RemoteHost> host) { m_source.SetHost(std::move(host)); }

void RemoteHostModule::Load(const ModuleSetup& setup, bool streamingAllowed)
{
    m_clients = std::make_unique<PeerStore>(setup.storePath);
    m_clients->Load();
    CreatePairing(setup);
    CreateConnections(setup);
    m_connections->SetInboundAllowed(streamingAllowed);
}

void RemoteHostModule::CreatePairing(const ModuleSetup& setup)
{
    m_pairing = std::make_unique<PairingManager>(PairingManager::Role::Inviter, m_thread, setup.identity,
        *m_clients, setup.signaling,
        PairingManager::Callbacks{
            .onChanged = [this] { m_callbacks.onChanged(); },
            .onPaired = [this](const PairedPeer& peer) { m_callbacks.onPaired(peer.deviceId); },
            .onFailed = [this](const std::string& reason) { Notice("pairingFailed", "", reason); },
        });
    m_pairing->SetDeviceName(setup.deviceName);
}

void RemoteHostModule::CreateConnections(const ModuleSetup& setup)
{
    m_connections = std::make_unique<PeerConnections>(PeerConnections::Mode::Answer, m_thread, setup.identity,
        *m_clients, setup.path,
        PeerConnections::Callbacks{
            .onChanged = [this] { m_callbacks.onChanged(); },
            .onMessage = [this](const std::string& peerId, const std::string& text) { OnMessage(peerId, text); },
            .onBinary = [this](const std::string& peerId, std::string bytes) { OnFrame(peerId, bytes); },
            .onLinkUp = [this](const std::string& peerId, std::shared_ptr<LinkTransport> transport) {
                OnLinkUp(peerId, std::move(transport));
            },
            .onLinkDown = [this](const std::string& peerId) { OnLinkDown(peerId); },
            .onPeerRenamed = [this](const std::string& peerId) { m_targets.Rename(peerId, NameOf(peerId)); },
        });
    m_connections->SetAppVersion(setup.appVersion);
    m_connections->SetDeviceName(setup.deviceName);
}

// Everything libdatachannel holds is closed here, on the thread.
void RemoteHostModule::Shutdown()
{
    m_push.FailAll();
    m_pairing.reset();
    m_adapters.clear();
    m_connections.reset();
}

void RemoteHostModule::SetAppVersion(const std::string& version)
{
    if (m_connections)
    {
        m_connections->SetAppVersion(version);
    }
}

void RemoteHostModule::SetDeviceName(const std::string& name)
{
    if (m_pairing)
    {
        m_pairing->SetDeviceName(name);
    }
    if (m_connections)
    {
        m_connections->SetDeviceName(name);
    }
}

void RemoteHostModule::SetStreamingAllowed(bool allowed)
{
    if (m_connections)
    {
        m_connections->SetInboundAllowed(allowed);
    }
}

void RemoteHostModule::OpenInvite()
{
    if (m_pairing)
    {
        m_pairing->OpenInvite();
    }
}

void RemoteHostModule::CancelPairing()
{
    if (m_pairing)
    {
        m_pairing->Cancel();
    }
}

void RemoteHostModule::CloseAll()
{
    CancelPairing();
    if (m_connections)
    {
        m_connections->CloseAll();
    }
}

void RemoteHostModule::CloseServiceLinks()
{
    CancelPairing();
    if (m_connections)
    {
        m_connections->CloseServiceLinks();
    }
}

void RemoteHostModule::Remove(const std::string& deviceId)
{
    if (!m_clients || !m_clients->Find(deviceId))
    {
        return;
    }
    Log::Info(LogCategory::Remote, "removed client {} ({})", m_clients->NameOf(deviceId), deviceId);
    m_connections->Forget(deviceId);
    m_clients->Remove(deviceId);
    m_callbacks.onChanged();
}

void RemoteHostModule::Ping(const std::string& deviceId)
{
    if (m_connections)
    {
        m_connections->Ping(deviceId);
    }
}

bool RemoteHostModule::Has(const std::string& deviceId) const { return m_clients && m_clients->Find(deviceId); }

void RemoteHostModule::AddPaired(PairedPeer peer)
{
    if (!m_clients)
    {
        return;
    }
    const auto deviceId = peer.deviceId;
    Log::Info(LogCategory::Remote, "paired on this network with client {} ({})", peer.name, deviceId);
    m_clients->Add(std::move(peer));
    m_callbacks.onPaired(deviceId);
    m_callbacks.onChanged();
}

std::vector<RemotePeerState> RemoteHostModule::Peers() const
{
    auto peers = m_connections ? m_connections->PeerStates() : std::vector<RemotePeerState>{};
    for (auto& peer : peers)
    {
        peer.receiverTargets = m_targets.Of(peer.deviceId);
        peer.pushAllowed = false;
    }
    return peers;
}

RemotePairingState RemoteHostModule::Pairing() const
{
    if (!m_pairing)
    {
        return {};
    }
    const auto& status = m_pairing->GetStatus();
    return {status.stage, status.link, status.expiresAtUnixSeconds};
}

std::size_t RemoteHostModule::Count() const { return m_clients ? m_clients->All().size() : 0; }

std::string RemoteHostModule::NameOf(const std::string& deviceId) const
{
    return m_clients ? m_clients->NameOf(deviceId) : deviceId.substr(0, 8);
}

// ---- From the router --------------------------------------------------------

void RemoteHostModule::OnSignalingReady()
{
    if (m_pairing)
    {
        m_pairing->OnSignalingReady();
    }
}

// Open links are direct and stay up without the service.
void RemoteHostModule::OnSignalingLost()
{
    if (m_pairing)
    {
        m_pairing->OnSignalingLost();
    }
}

void RemoteHostModule::HandleServiceMessage(const std::string& type, const std::string& text)
{
    if (!m_pairing || m_pairing->HandleMessage(type, text) || type != "error")
    {
        return;
    }
    if (const auto error = ReadSignalError(text))
    {
        m_connections->HandleSignalError(error->requestId, error->code);
    }
}

void RemoteHostModule::HandleSdpSignal(const std::string& from, const std::string& payloadText)
{
    if (m_connections)
    {
        m_connections->HandleSdpSignal(from, payloadText);
    }
}

void RemoteHostModule::HandleUndeliveredSdp(const std::string& to, const std::string& payloadText)
{
    if (m_connections)
    {
        m_connections->HandleUndelivered(to, payloadText);
    }
}

void RemoteHostModule::HandlePairSignal(const std::string& from, const std::string& payloadText)
{
    if (m_pairing)
    {
        m_pairing->HandlePairSignal(from, payloadText);
    }
}

// ---- Links ------------------------------------------------------------------

// The link's pairing is the only authorization: every peer here is a
// client.
void RemoteHostModule::OnMessage(const std::string& peerId, const std::string& text)
{
    const auto message = signaling::Read<signaling::Envelope>(text);
    if (message && OnPushMessage(peerId, message->type, text))
    {
        return;
    }
    if (message && !m_source.HandleMessage(peerId, message->type, text))
    {
        Log::Debug(LogCategory::Remote, "unhandled {} from client {}", message->type, peerId.substr(0, 8));
    }
}

// What a client tells about pushing to it: its targets, a request's
// result, the pushed playback's status.
bool RemoteHostModule::OnPushMessage(const std::string& peerId, const std::string& type, const std::string& text)
{
    using Self = RemoteHostModule;
    static constexpr NameTable<MessageHandler<Self>, 3> kHandlers{{
        {"receiverTargets", &ReadThen<ReceiverTargetsMessage, &Self::OnReceiverTargets>},
        {"castStatus", &ReadThen<CastStatusMessage, &Self::OnCastStatus>},
        {"castRequestResult", &PassText<&Self::OnCastRequestResult>},
    }};
    return Dispatch(kHandlers, *this, type, peerId, text);
}

void RemoteHostModule::OnReceiverTargets(const std::string& peerId, const ReceiverTargetsMessage& message)
{
    Log::Info(LogCategory::Remote, "client {} offers {} devices to play on", NameOf(peerId), message.targets.size());
    m_targets.Set(peerId, NameOf(peerId), message.targets);
    m_callbacks.onChanged();
}

void RemoteHostModule::OnCastStatus(const std::string& peerId, CastStatusMessage status)
{
    m_targets.SetStatus(peerId, std::move(status));
}

void RemoteHostModule::OnCastRequestResult(const std::string& peerId, const std::string& text)
{
    m_push.HandleResult(peerId, text);
}

void RemoteHostModule::OnFrame(const std::string& peerId, const std::string& bytes)
{
    const auto frame = forward::Decode(bytes);
    const auto adapter = m_adapters.find(peerId);
    if (frame && adapter != m_adapters.end())
    {
        adapter->second->OnFrame(*frame);
    }
}

void RemoteHostModule::OnLinkUp(const std::string& peerId, std::shared_ptr<LinkTransport> transport)
{
    if (transport)
    {
        m_adapters[peerId] = std::make_unique<ForwardingAdapter>(std::move(transport), m_source.AdapterHost());
    }
    m_source.OnLinkUp(peerId);
}

// Cancels the client's requests: they end now rather than at their
// timeouts.
void RemoteHostModule::OnLinkDown(const std::string& peerId)
{
    Log::Info(LogCategory::Remote, "forwarding for client {} closed", peerId.substr(0, 8));
    m_adapters.erase(peerId);
    m_push.OnLinkDown(peerId);
    m_targets.Forget(peerId);
    m_callbacks.onChanged();
}

void RemoteHostModule::Notice(
    const std::string& code, const std::string& peerId, const std::string& reason, const std::string& file)
{
    m_callbacks.onNotice(
        {.code = code, .peer = peerId.empty() ? "" : NameOf(peerId), .reason = reason, .file = file, .items = {}, .device = {}});
}

RemoteSource::Callbacks RemoteHostModule::SourceCallbacks()
{
    return {
        .send = [this](const std::string& peerId,
                    const std::string& text) {
            if (m_connections)
            {
                m_connections->Send(peerId, text);
            }
        },
        .onNotice = [this](const std::string& code, const std::string& peerId,
                        const std::string& file) { Notice(code, peerId, "", file); },
        .nameOf = [this](const std::string& peerId) { return NameOf(peerId); },
    };
}

}  // namespace mango::remote
