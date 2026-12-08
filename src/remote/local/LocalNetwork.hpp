#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../RemoteState.hpp"
#include "../identity/DeviceIdentity.hpp"
#include "LanPairing.hpp"
#include "LocalAnnouncer.hpp"
#include "LocalBrowser.hpp"
#include "LocalSignalingClient.hpp"
#include "LocalSignalingServer.hpp"
#include "PairingThrottle.hpp"
#include "threading/SessionThread.hpp"

namespace mango::remote
{

// Remote streaming on the local network, without the signaling service:
// announces this Mango as
// _mango._tcp, browses for the others, runs local signaling, carries
// signals to the peers seen here, and pairs with a nearby Mango by a code
// both screens show. It meets the rest of remote streaming in two places
// only: a finished pairing is saved to the usual peer list (onPaired), and
// signals in and out go through the same router and SignalPath as the
// service's.
//
// Lives on the remote thread; the browser's results are posted there.
class LocalNetwork
{
   public:
    // How long a pairing may take, from the pick to both Pairs.
    static constexpr std::chrono::minutes kPairingTimeout{2};

    // How often the LAN address is checked between Start and Stop: on
    // another one, local signaling and the announcement start over there.
    static constexpr std::chrono::seconds kNetworkCheckInterval{10};

    struct Options
    {
        // Empty: this platform's (LocalAnnouncer::Create, LocalBrowser::Create).
        std::function<std::unique_ptr<LocalAnnouncer>()> makeAnnouncer;
        std::function<std::unique_ptr<LocalBrowser>()> makeBrowser;
        // Where local signaling listens. Empty: this machine's LAN address.
        std::string bindAddress;
    };

    struct Callbacks
    {
        // A "signal" for this device ({from, payload}), for the router.
        std::function<void(const std::string& text)> onSignal;
        // A signal's payload that couldn't reach peerId on this network
        // (its server didn't answer). The peer counts as not nearby until
        // it announces another address or port.
        std::function<void(const std::string& peerId, const std::string& payload)> onUndelivered;
        // The nearby list or the pairing changed.
        std::function<void()> onChanged;
        // These deviceIds are seen on this network now.
        std::function<void(const std::set<std::string>& deviceIds)> onNearbyChanged;
        // deviceId showed up on this network.
        std::function<void(const std::string& deviceId)> onPeerSeen;
        // Both users pressed Pair: save the peer.
        std::function<void(const LanPairing& pairing)> onPaired;
        std::function<void(const std::string& reason)> onPairingFailed;
        // "", "client", "source" or "both" (see RemoteNearbyDevice::paired).
        std::function<std::string(const std::string& deviceId)> pairedAs;
    };

    LocalNetwork(SessionThread& thread, const DeviceIdentity& identity, Options options, Callbacks callbacks);
    ~LocalNetwork();

    LocalNetwork(const LocalNetwork&) = delete;
    LocalNetwork& operator=(const LocalNetwork&) = delete;

    // role and kind as in LocalAnnouncement. Without a network now, it
    // starts once there is one.
    void Start(const std::string& deviceName, const std::string& role, const std::string& kind);
    void Stop();
    [[nodiscard]] bool IsRunning() const { return m_running; }

    void SetDeviceName(const std::string& name);

    // ---- Signals to paired peers (SignalPath::Local)

    [[nodiscard]] bool IsNearby(const std::string& deviceId) const;
    bool SendSignal(const std::string& peerId, const std::string& payload);

    // ---- Pairing

    // While open, this device names itself and takes pairing requests.
    // Kept across Stop and Start: it follows the list on screen.
    void OpenPairing();
    void ClosePairing();

    // direction "play" (this device plays peerId's library) or "share".
    // false when peerId isn't nearby, pairing is paused, or one runs.
    bool Pair(const std::string& peerId, const std::string& direction);
    void ConfirmPairing(bool accept);

    // ---- State

    [[nodiscard]] bool IsPairingOpen() const { return m_pairingOpen; }
    [[nodiscard]] std::vector<RemoteNearbyDevice> Devices() const;
    [[nodiscard]] RemoteLanPairingState PairingState() const;

    // This build's: "mac", "pc", "linux", "phone" (iPhone) or "tv" (Apple TV).
    [[nodiscard]] static std::string ThisKind();

   private:
    // Start and Stop, without the network watch.
    void StartListening();
    void StopListening();

    // Every kNetworkCheckInterval while wanted, unless Options::bindAddress
    // fixes the address.
    void WatchNetwork();
    void CheckNetwork();

    void OnBrowsed(const std::vector<NearbyMango>& devices);
    void Announce();
    [[nodiscard]] bool ShouldNameItself() const;

    // Messages in, from the server (connection) or a client (none).
    bool OnMessage(std::optional<LocalSignalingServer::ConnectionId> connection, const std::string& type,
        const std::string& text);
    bool OnSignal(std::optional<LocalSignalingServer::ConnectionId> connection, const std::string& text);
    bool OnPairMessage(std::optional<LocalSignalingServer::ConnectionId> connection, const std::string& text);
    bool OnPairRequest(const LanPairMessage& request);
    void OnServerClosed(LocalSignalingServer::ConnectionId connection);

    // Out: a client to the peer's server, or the connection it came in on.
    bool SendTo(const std::string& peerId, const std::string& text);
    [[nodiscard]] LocalSignalingClient* ClientFor(const std::string& peerId);
    void OnUndelivered(const std::string& peerId, const std::vector<std::string>& texts);
    [[nodiscard]] bool IsUnreachable(const std::string& peerId, const NearbyMango& device) const;
    // The peers whose unreachable address changed: worth trying again.
    [[nodiscard]] std::vector<std::string> ForgetStaleUnreachable(const std::map<std::string, NearbyMango>& nearby);
    void Refuse(const LanPairMessage& request);
    void OnClientClosed(const std::string& peerId);

    void FlushPairing();
    void AfterPairingStep();
    void SchedulePairingTimeout();
    void EndPairing();

    SessionThread& m_thread;
    const DeviceIdentity& m_identity;
    Options m_options;
    Callbacks m_callbacks;

    std::unique_ptr<LocalAnnouncer> m_announcer;
    std::unique_ptr<LocalBrowser> m_browser;
    LocalSignalingServer m_server;
    bool m_running = false;
    // Between Start and Stop, running or waiting for a network.
    bool m_wanted = false;
    // The address the last start tried; empty when there was none.
    std::string m_listenAddress;
    SessionThread::TimerId m_networkTimer = 0;

    std::string m_deviceName;
    std::string m_role;
    std::string m_kind;
    std::optional<LocalAnnouncement> m_announced;

    // By deviceId, this device left out.
    std::map<std::string, NearbyMango> m_nearby;
    std::map<std::string, std::unique_ptr<LocalSignalingClient>> m_clients;
    std::map<std::string, LocalSignalingServer::ConnectionId> m_inbound;
    // By deviceId: the address and port its server didn't answer on.
    std::map<std::string, std::string> m_unreachable;

    bool m_pairingOpen = false;
    std::optional<LanPairing> m_pairing;
    std::string m_pairingError;
    bool m_pairingDone = false;
    SessionThread::TimerId m_pairingTimer = 0;
    PairingThrottle m_throttle;

    // Posted tasks hold it weakly: dropped once this is gone.
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};

}  // namespace mango::remote
