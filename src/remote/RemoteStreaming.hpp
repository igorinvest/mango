#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "RemoteMode.hpp"
#include "RemoteState.hpp"

namespace mango
{

struct LibraryEntry;

namespace remote
{
class RemoteCore;
class LocalAnnouncer;
class LocalBrowser;
}  // namespace remote

// Where RemoteStreaming keeps its files and which service it talks to;
// tests change them.
struct RemoteOptions
{
    // identity.json, clients.json and sources.json. Empty: <app data>/remote.
    std::filesystem::path folder;
    // The signaling service (wss://…/v1). Empty: "remoteSignalingUrl" in
    // settings.json, else the build's MANGO_SIGNALING_URL, when useSettings;
    // else none (stays disconnected).
    std::string signalingUrl;
    // Read and write "remoteStreamingMode", "remoteStreamingAllowed" and
    // "remoteDeviceName" in settings.json. Off: starts in RemoteMode::Off,
    // named after the host.
    bool useSettings = true;

    // Pairing and connecting on the local network. Off: the service only.
    bool localNetwork = true;
    // Where local signaling listens; empty: this machine's LAN address.
    std::string localBindAddress;
    // For tests: discovery that isn't the system's mDNS.
    std::function<std::unique_ptr<remote::LocalAnnouncer>()> makeLocalAnnouncer;
    std::function<std::unique_ptr<remote::LocalBrowser>()> makeLocalBrowser;
};

// Remote streaming between two Mango apps: this device's identity,
// pairing through the signaling service, an encrypted WebRTC data channel
// to each paired device opened with the hello handshake, and over it HTTP
// forwarding, the sources' libraries and remote playback. Owned by Engine
// (Engine::GetRemote).
//
// Each device has two independent sides: as a host, its clients play its
// library; as a client, it plays its sources' libraries. Two devices can
// be each other's client and source at once, with a link per direction.
//
// Playing a remote video needs nothing from this class: its library entry
// (see GetLibraryEntries) goes through Engine's and Session's usual
// calls, which start it on the peer and cast B's /remote/... URL.
//
// Commands return immediately; the work happens on its own thread. The app
// learns about changes from the handler and reads GetStateJson (a
// RemoteState).
class RemoteStreaming
{
   public:
    explicit RemoteStreaming(RemoteOptions options = {});
    ~RemoteStreaming();

    RemoteStreaming(const RemoteStreaming&) = delete;
    RemoteStreaming& operator=(const RemoteStreaming&) = delete;

    // Loads the device key and paired peers (returns once they're loaded),
    // and starts what the saved mode uses. A second call does nothing.
    void Start();

    // Closes every link and the service's socket. Commands are ignored
    // afterwards.
    void Shutdown();

    // Called on the remote thread after each change. Keep it short.
    void SetChangedHandler(std::function<void()> handler);

    // Called on the remote thread with each new notice (also kept in the
    // state's notice). The session uses it to add remote notices to its own
    // list (see Session's "notice" part). Keep it short.
    void SetNoticeHandler(std::function<void(const RemoteNotice&)> handler);

    // A RemoteState as JSON. Any thread.
    [[nodiscard]] std::string GetStateJson() const;

    // The app's version, sent in hello. Call before Start.
    void SetAppVersion(const std::string& version);

    // Saved in settings.json ("remoteStreamingMode"; when it's missing,
    // the older "remoteStreamingEnabled" true means Everywhere). Off: closes
    // everything. Local: the local network only; the service's socket and
    // the links that went through it close. Everywhere: also stays connected
    // to the service so paired devices can reach this one from anywhere.
    // Nothing else changes the mode.
    void SetMode(RemoteMode mode);

    // Saved in settings.json ("remoteStreamingAllowed", default on). Off:
    // clients' connections to this one are refused and open ones close;
    // pairing, the service and this device's links to its sources keep
    // working. A new client's pairing turns it back on.
    void SetStreamingAllowed(bool allowed);

    // The name paired devices show this one under, sent when pairing.
    // Saved in settings.json ("remoteDeviceName"); default: the host name.
    void SetDeviceName(const std::string& name);

    // ---- Host: devices that play this one's library ("clients")

    // Opens an invite; its link appears in the state's hostPairing once the
    // service accepted it. The device that joins becomes a client. Needs
    // RemoteMode::Everywhere: ignored otherwise.
    void OpenInvite();
    void CancelHostPairing();

    // Forgets the client: its link closes and its signals are ignored from
    // now on. The same device stays a source if it is one.
    void RemoveClient(const std::string& deviceId);

    // Sends a ping over the data channel; the round trip shows up as the
    // device's pingMs.
    void PingClient(const std::string& deviceId);

    // ---- Client: devices whose libraries this one plays ("sources")

    // Joins the invite behind link ("mango://pair?…"); the device that
    // showed it becomes a source. false when link isn't one. Needs
    // RemoteMode::Everywhere: ignored otherwise.
    bool JoinInvite(const std::string& link);
    void CancelClientPairing();

    // This device connects to its sources by itself; these are for a UI's
    // Connect/Disconnect and for tests.
    void ConnectSource(const std::string& deviceId);
    void DisconnectSource(const std::string& deviceId);

    // Forgets the source: its link closes and its library goes. The same
    // device stays a client if it is one.
    void RemoveSource(const std::string& deviceId);
    void PingSource(const std::string& deviceId);

    // Every source's library, each entry with remotePeerId set (see
    // LibraryEntry). Fetched when the source
    // connects; it stays listed while its link is down. Any thread.
    [[nodiscard]] std::vector<LibraryEntry> GetLibraryEntries() const;

    // ---- Pairing on the local network

    // While the Nearby devices list is on screen: this device names itself
    // to the Mangos on the network and takes their pairing requests, while
    // remote streaming isn't off. The list is the state's nearby.
    void OpenNearbyPairing();
    void CloseNearbyPairing();

    // Pairs with a nearby Mango: direction "play" (this device plays its
    // library) or "share" (it plays this device's). Both screens then show
    // the state's lanPairing code with Pair and Cancel.
    void PairNearby(const std::string& deviceId, const std::string& direction);

    // Pair (true) or Cancel (false) on the code sheet, on either side.
    void ConfirmNearbyPairing(bool accept);

    // ---- Pushing

    // Lets the source play videos on this device's TVs and player ("Allow
    // <source> to play on this device"). Saved with it; off by default.
    void SetPushAllowed(const std::string& deviceId, bool allowed);

    // Fetches the source's library again (after it added videos).
    void RefreshLibrary(const std::string& deviceId);

    // Called on a worker thread after a source's library changed.
    void SetLibraryChangedHandler(std::function<void()> handler);

    // The engine's way in (internal: Engine wires the HTTP server and the
    // library to it).
    [[nodiscard]] remote::RemoteCore& Core() { return *m_core; }

   private:
    std::unique_ptr<remote::RemoteCore> m_core;
};

}  // namespace mango
