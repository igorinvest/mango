// Remote streaming on one network: direct playback's path choice.

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <glaze/glaze.hpp>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "TestCheck.hpp"
#include "network/NetworkUtils.hpp"
#include "remote/RemoteCore.hpp"
#include "remote/RemoteStreaming.hpp"
#include "remote/identity/DeviceIdentity.hpp"
#include "remote/local/LanPairing.hpp"
#include "remote/local/LanPairingProof.hpp"
#include "remote/local/LocalAnnouncer.hpp"
#include "remote/local/LocalBrowser.hpp"
#include "remote/local/LocalSignalingServer.hpp"
#include "remote/local/PairingThrottle.hpp"
#include "remote/local/SignalPath.hpp"
#include "remote/push/PushReceiver.hpp"
#include "remote/signaling/SignalingMessages.hpp"
#include "remote/streaming/DirectPath.hpp"
#include "threading/SessionThread.hpp"

using namespace mango::remote;

namespace
{

// ---- Direct playback ---------------------------------------------------------

const DirectPath::Offer kOffer{.directUrl = "http://192.168.1.20:8080", .streamId = "s1", .probe = "abc123"};

DirectPath::Inputs HomeNetwork()
{
    return {.enabled = true,
        .failedBefore = false,
        .seenNearby = false,
        .interfaces = {{"lo0", "127.0.0.1", NetworkInterfaceKind::Loopback, 8},
            {"utun3", "10.8.0.2", NetworkInterfaceKind::Tunnel, 24},
            {"en0", "192.168.1.5", NetworkInterfaceKind::Other, 24}}};
}

// Answers the probe path with body; counts the requests.
struct FakeFetch
{
    std::optional<std::string> body;
    int calls = 0;
    std::string lastUrl;

    DirectPath::Fetch Get()
    {
        return [this](const std::string& serverUrl, const std::string& path, std::chrono::milliseconds) {
            ++calls;
            lastUrl = serverUrl + path;
            return body;
        };
    }
};

void DirectPathHosts()
{
    Check(DirectPath::HostOf("http://192.168.1.20:8080") == "192.168.1.20", "IPv4 host");
    Check(!DirectPath::HostOf("http://mango.local:8080"), "no names");
    Check(!DirectPath::HostOf("http://300.1.1.1:8080"), "no bad octets");
    Check(!DirectPath::HostOf("https://192.168.1.20:8080"), "http only");
    Check(!DirectPath::HostOf("http://192.168.1.20:8080/x"), "no path");
}

void DirectPathSubnets()
{
    const auto interfaces = HomeNetwork().interfaces;
    Check(DirectPath::SameSubnet("192.168.1.200", interfaces), "same /24");
    Check(!DirectPath::SameSubnet("192.168.2.20", interfaces), "another /24");
    Check(!DirectPath::SameSubnet("10.8.0.9", interfaces), "a tunnel doesn't count");
    Check(!DirectPath::SameSubnet("127.0.0.2", interfaces), "loopback doesn't count");
    Check(DirectPath::SameSubnet("10.1.200.3", {{"eth0", "10.1.2.3", NetworkInterfaceKind::Ethernet, 16}}), "a /16");
    Check(DirectPath::SameSubnet("10.1.2.99", {{"eth0", "10.1.2.3", NetworkInterfaceKind::Ethernet, 0}}),
        "unknown prefix: /24");
}

void DirectPathChoice()
{
    FakeFetch fetch{.body = "abc123\n"};
    auto choice = DirectPath::Choose(kOffer, HomeNetwork(), fetch.Get());
    Check(choice.direct, "same subnet and a matching probe: direct");
    Check(fetch.lastUrl == "http://192.168.1.20:8080/stream/s1/direct-probe.txt", "probes the stream's file");

    fetch = FakeFetch{.body = "something else"};
    Check(!DirectPath::Choose(kOffer, HomeNetwork(), fetch.Get()).direct, "wrong body: relay");

    fetch = FakeFetch{.body = std::nullopt};
    Check(!DirectPath::Choose(kOffer, HomeNetwork(), fetch.Get()).direct, "timeout: relay");

    fetch = FakeFetch{.body = "abc123"};
    auto away = HomeNetwork();
    away.interfaces = {{"en0", "172.16.4.2", NetworkInterfaceKind::WiFi, 24}};
    choice = DirectPath::Choose(kOffer, away, fetch.Get());
    Check(!choice.direct && fetch.calls == 0, "another subnet: relay without a request");

    away.seenNearby = true;
    Check(DirectPath::Choose(kOffer, away, fetch.Get()).direct, "seen nearby skips the subnet check");

    auto off = HomeNetwork();
    off.enabled = false;
    Check(!DirectPath::Choose(kOffer, off, fetch.Get()).direct, "setting off: relay");

    auto failed = HomeNetwork();
    failed.failedBefore = true;
    Check(!DirectPath::Choose(kOffer, failed, fetch.Get()).direct, "fell back before: relay");

    Check(!DirectPath::Choose({}, HomeNetwork(), fetch.Get()).direct, "an older A offers nothing: relay");
}

// ---- Pairing on the network ----------------------------------------------------

LanPairing::Self SelfOf(const DeviceIdentity& identity, const std::string& name)
{
    return {.deviceId = identity.DeviceId(), .publicKey = identity.PublicKey(), .name = name, .kind = "mac"};
}

// Delivers everything each side has to send to the other until neither has more.
void Exchange(LanPairing& a, LanPairing& b)
{
    for (int round = 0; round < 8; ++round)
    {
        auto fromA = a.TakeOutgoing();
        auto fromB = b.TakeOutgoing();
        if (fromA.empty() && fromB.empty())
        {
            return;
        }
        for (const auto& message : fromA)
        {
            b.Handle(message);
        }
        for (const auto& message : fromB)
        {
            a.Handle(message);
        }
    }
}

struct PairedDevices
{
    DeviceIdentity picker = *DeviceIdentity::CreateInMemory();
    DeviceIdentity other = *DeviceIdentity::CreateInMemory();
};

void LanPairingProofBasics()
{
    const auto key = DeviceIdentity::CreateInMemory()->PublicKey();
    const auto nonce = LanPairingProof::NewNonce();
    Check(nonce.size() == 64, "a 256-bit nonce");
    const auto commitment = LanPairingProof::Commit(nonce, key);
    Check(commitment && LanPairingProof::CheckCommitment(*commitment, nonce, key), "a commitment checks");
    Check(!LanPairingProof::CheckCommitment(*commitment, LanPairingProof::NewNonce(), key), "another nonce doesn't");
    const auto code = LanPairingProof::Code(key, key, nonce, nonce);
    Check(code && code->size() == 6, "six digits");
    Check(!LanPairingProof::Code("bad", key, nonce, nonce), "a bad key gives no code");
}

void LanPairingMatchingCodes()
{
    PairedDevices devices;
    auto picker = LanPairing::Pick(SelfOf(devices.picker, "Office Mac"), devices.other.DeviceId(), "play");
    auto requests = picker.TakeOutgoing();
    Check(requests.size() == 1 && requests[0].step == "request" && !requests[0].commitment.empty(),
        "the request carries only a commitment");
    Check(requests[0].publicKey.empty(), "no key before the other side's");

    auto other = LanPairing::Answer(SelfOf(devices.other, "Living Room Mac"), requests[0]);
    Check(other.has_value(), "the other side answers");
    Exchange(picker, *other);

    Check(picker.GetStage() == LanPairing::Stage::Comparing && other->GetStage() == LanPairing::Stage::Comparing,
        "both compare");
    Check(!picker.Code().empty() && picker.Code() == other->Code(), "the same code on both screens");
    Check(!picker.IsHost() && other->IsHost(), "play: the other side's library is shared");
    Check(picker.PeerInfo().name == "Living Room Mac" && other->PeerInfo().name == "Office Mac", "names exchanged");
    Check(other->PeerInfo().publicKey == devices.picker.PublicKey(), "keys exchanged");

    picker.Confirm(true);
    Exchange(picker, *other);
    Check(picker.GetStage() == LanPairing::Stage::WaitingForOther, "waits for the other user");
    other->Confirm(true);
    Exchange(picker, *other);
    Check(picker.GetStage() == LanPairing::Stage::Paired && other->GetStage() == LanPairing::Stage::Paired,
        "paired once both pressed Pair");
}

void LanPairingShareDirection()
{
    PairedDevices devices;
    auto picker = LanPairing::Pick(SelfOf(devices.picker, "A"), devices.other.DeviceId(), "share");
    auto other = LanPairing::Answer(SelfOf(devices.other, "B"), picker.TakeOutgoing().front());
    Exchange(picker, *other);
    Check(picker.IsHost() && !other->IsHost(), "share: the picker's library is shared");
    Check(picker.Code() == other->Code(), "codes match");
}

// A device in the middle swaps in its own key after seeing the commitment.
void LanPairingBrokenCommitment()
{
    PairedDevices devices;
    auto picker = LanPairing::Pick(SelfOf(devices.picker, "A"), devices.other.DeviceId(), "play");
    auto other = LanPairing::Answer(SelfOf(devices.other, "B"), picker.TakeOutgoing().front());
    picker.Handle(other->TakeOutgoing().front());

    auto reveal = picker.TakeOutgoing().front();
    reveal.nonce = LanPairingProof::NewNonce();
    other->Handle(reveal);
    Check(other->GetStage() == LanPairing::Stage::Failed && other->Error() == "badCommitment",
        "a reveal that doesn't match the commitment fails");
}

void LanPairingMismatchedDeviceId()
{
    PairedDevices devices;
    const auto impostor = *DeviceIdentity::CreateInMemory();
    auto picker = LanPairing::Pick(SelfOf(devices.picker, "A"), devices.other.DeviceId(), "play");
    auto other = LanPairing::Answer(SelfOf(devices.other, "B"), picker.TakeOutgoing().front());
    auto keys = other->TakeOutgoing().front();
    keys.publicKey = impostor.PublicKey();
    picker.Handle(keys);
    Check(picker.GetStage() == LanPairing::Stage::Failed && picker.Error() == "badKey",
        "a key that isn't the announced deviceId's fails");
}

void LanPairingCancel()
{
    PairedDevices devices;
    auto picker = LanPairing::Pick(SelfOf(devices.picker, "A"), devices.other.DeviceId(), "play");
    auto other = LanPairing::Answer(SelfOf(devices.other, "B"), picker.TakeOutgoing().front());
    Exchange(picker, *other);
    other->Confirm(false);
    Exchange(picker, *other);
    Check(other->GetStage() == LanPairing::Stage::Failed && other->Error() == "cancelled", "cancelled here");
    Check(picker.GetStage() == LanPairing::Stage::Failed && picker.Error() == "peerCancelled", "and there");

    Check(!LanPairing::Answer(SelfOf(devices.other, "B"), LanPairMessage{.step = "keys"}), "not a request");
}

// ---- Signal path ----------------------------------------------------------------

void SignalPathChoice()
{
    bool serviceReady = false;
    std::vector<std::string> sentToService;
    std::vector<std::string> sentLocally;
    SignalPath path({.isReady = [&] { return serviceReady; },
        .nextRequestId = [] { return std::string("m1"); },
        .send = [&](const std::string& text) {
            sentToService.push_back(text);
            return true;
        }});

    Check(path.RouteTo("peer") == SignalPath::Route::None, "no service, no LAN: no path");
    Check(!path.Send("peer", "{}"), "nothing sent");

    serviceReady = true;
    Check(path.RouteTo("peer") == SignalPath::Route::Service, "the service");
    Check(path.Send("peer", R"({"kind":"offer"})") == "m1", "its request id comes back");
    Check(sentToService.size() == 1 && sentToService[0].contains(R"("to":"peer")"), "a signal to the peer");

    path.SetLocal({.isNearby = [](const std::string& peerId) { return peerId == "near"; },
        .send = [&](const std::string&, const std::string& payload) {
            sentLocally.push_back(payload);
            return true;
        }});
    Check(path.IsLocal("near") && !path.IsLocal("peer"), "a peer seen nearby goes over the LAN");
    Check(path.Send("near", "{}") == "" && sentLocally.size() == 1, "sent locally, no request id");

    serviceReady = false;
    Check(path.CanReach("near") && !path.CanReach("peer"), "the LAN works with no service");
}

void PairingThrottleLimits()
{
    PairingThrottle throttle;
    const auto t0 = PairingThrottle::Clock::now();
    throttle.NoteFailure(t0);
    throttle.NoteFailure(t0 + std::chrono::minutes(1));
    Check(!throttle.IsPaused(t0 + std::chrono::minutes(1)), "two failures: still open");
    throttle.NoteFailure(t0 + std::chrono::minutes(2));
    Check(throttle.IsPaused(t0 + std::chrono::minutes(3)), "the third pauses requests");
    Check(!throttle.IsPaused(t0 + std::chrono::minutes(8)), "for five minutes");

    PairingThrottle spread;
    spread.NoteFailure(t0);
    spread.NoteFailure(t0 + std::chrono::minutes(6));
    spread.NoteFailure(t0 + std::chrono::minutes(7));
    Check(!spread.IsPaused(t0 + std::chrono::minutes(7)), "failures more than 5 minutes apart don't add up");
}

// ---- Two engines on one machine, no signaling service ------------------------------

// mDNS for the test: every announcement, at 127.0.0.1, seen by every browser.
class FakeLan
{
   public:
    void Announce(const LocalAnnouncement& announcement)
    {
        std::vector<LocalBrowser::Handler> handlers;
        std::vector<NearbyMango> devices;
        {
            std::lock_guard lock(m_mutex);
            if (m_hidden.contains(announcement.deviceId))
            {
                return;
            }
            auto seen = announcement;
            if (const auto pinned = m_pinnedPorts.find(seen.deviceId); pinned != m_pinnedPorts.end())
            {
                seen.port = pinned->second;
            }
            m_devices[announcement.deviceId] = NearbyMango{seen, "127.0.0.1"};
            m_latest[announcement.deviceId] = announcement;
            handlers = Handlers();
            devices = DevicesLocked();
        }
        for (const auto& handler : handlers)
        {
            handler(devices);
        }
    }

    // A stale record: deviceId shows at this port, whatever it announces.
    void PinPort(const std::string& deviceId, int port)
    {
        std::lock_guard lock(m_mutex);
        m_pinnedPorts[deviceId] = port;
    }

    // The record catches up with deviceId's latest announcement.
    void Unpin(const std::string& deviceId)
    {
        std::optional<LocalAnnouncement> latest;
        {
            std::lock_guard lock(m_mutex);
            m_pinnedPorts.erase(deviceId);
            if (const auto found = m_latest.find(deviceId); found != m_latest.end())
            {
                latest = found->second;
            }
        }
        if (latest)
        {
            Announce(*latest);
        }
    }

    // Its announcements reach no one until it's announced again after
    // Unhide: a browser that hasn't caught up.
    void Hide(const std::string& deviceId)
    {
        {
            std::lock_guard lock(m_mutex);
            m_hidden.insert(deviceId);
        }
        Withdraw(deviceId);
    }

    void Withdraw(const std::string& deviceId)
    {
        std::vector<LocalBrowser::Handler> handlers;
        std::vector<NearbyMango> devices;
        {
            std::lock_guard lock(m_mutex);
            m_devices.erase(deviceId);
            handlers = Handlers();
            devices = DevicesLocked();
        }
        for (const auto& handler : handlers)
        {
            handler(devices);
        }
    }

    int AddBrowser(LocalBrowser::Handler handler)
    {
        std::vector<NearbyMango> devices;
        int id = 0;
        {
            std::lock_guard lock(m_mutex);
            id = m_nextId++;
            m_browsers[id] = handler;
            devices = DevicesLocked();
        }
        handler(devices);
        return id;
    }

    void RemoveBrowser(int id)
    {
        std::lock_guard lock(m_mutex);
        m_browsers.erase(id);
    }

   private:
    std::vector<LocalBrowser::Handler> Handlers() const
    {
        std::vector<LocalBrowser::Handler> handlers;
        for (const auto& [id, handler] : m_browsers)
        {
            handlers.push_back(handler);
        }
        return handlers;
    }

    std::vector<NearbyMango> DevicesLocked() const
    {
        std::vector<NearbyMango> devices;
        for (const auto& [id, device] : m_devices)
        {
            devices.push_back(device);
        }
        return devices;
    }

    std::mutex m_mutex;
    std::map<std::string, NearbyMango> m_devices;
    std::map<std::string, LocalAnnouncement> m_latest;
    std::map<std::string, int> m_pinnedPorts;
    std::set<std::string> m_hidden;
    std::map<int, LocalBrowser::Handler> m_browsers;
    int m_nextId = 1;
};

class FakeAnnouncer final : public LocalAnnouncer
{
   public:
    explicit FakeAnnouncer(FakeLan& lan) : m_lan(lan) {}
    void Announce(const LocalAnnouncement& announcement) override
    {
        m_id = announcement.deviceId;
        m_lan.Announce(announcement);
    }
    void Stop() override { m_lan.Withdraw(m_id); }

   private:
    FakeLan& m_lan;
    std::string m_id;
};

class FakeBrowser final : public LocalBrowser
{
   public:
    explicit FakeBrowser(FakeLan& lan) : m_lan(lan) {}
    ~FakeBrowser() override { Stop(); }
    void Start(Handler handler) override { m_id = m_lan.AddBrowser(std::move(handler)); }
    void Stop() override
    {
        if (m_id != 0)
        {
            m_lan.RemoveBrowser(std::exchange(m_id, 0));
        }
    }

   private:
    FakeLan& m_lan;
    int m_id = 0;
};

std::filesystem::path FreshFolder(const std::string& name)
{
    const auto folder = std::filesystem::temp_directory_path() / ("mango-lan-test-" + name);
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    return folder;
}

bool WaitUntil(const std::function<bool()>& condition, std::chrono::seconds timeout)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end)
    {
        if (condition())
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return condition();
}

// A port nothing listens on: the service is set, but never reachable.
constexpr auto kUnreachableService = "ws://127.0.0.1:9/v1";

struct LanDevice
{
    LanDevice(FakeLan& lan, const std::string& name, mango::RemoteMode mode = mango::RemoteMode::Local,
        const std::string& signalingUrl = {})
        : remote(mango::RemoteOptions{.folder = FreshFolder(name),
              .signalingUrl = signalingUrl,
              .useSettings = false,
              .localNetwork = true,
              .localBindAddress = "127.0.0.1",
              .makeLocalAnnouncer = [&lan] { return std::make_unique<FakeAnnouncer>(lan); },
              .makeLocalBrowser = [&lan] { return std::make_unique<FakeBrowser>(lan); }})
    {
        remote.SetAppVersion("test-" + name);
        remote.Start();
        remote.SetDeviceName(name);
        remote.SetMode(mode);
    }

    mango::RemoteState State() const
    {
        mango::RemoteState state;
        std::ignore = glz::read<glz::opts{.error_on_unknown_keys = false}>(state, remote.GetStateJson());
        return state;
    }

    mango::RemoteStreaming remote;
};

std::string LinkOf(const std::vector<mango::RemotePeerState>& peers, const std::string& deviceId)
{
    const auto found = std::ranges::find(peers, deviceId, &mango::RemotePeerState::deviceId);
    return found != peers.end() ? found->link : std::string();
}

// The office (picker) plays the living room's library: both open Nearby
// devices, pair by the code and confirm. Checks fail the test.
void PairOnLan(LanDevice& livingRoom, LanDevice& office)
{
    const auto livingId = livingRoom.State().deviceId;
    Check(WaitUntil([&] { return !office.State().nearby.empty(); }, std::chrono::seconds(5)), "the office sees it");
    livingRoom.remote.OpenNearbyPairing();
    office.remote.OpenNearbyPairing();
    Check(WaitUntil([&] { return !office.State().nearby.empty() && office.State().nearby.front().pairingOpen; },
              std::chrono::seconds(5)),
        "its Nearby devices is open");
    office.remote.PairNearby(livingId, "play");
    Check(WaitUntil([&] { return livingRoom.State().lanPairing.stage == "comparing"; }, std::chrono::seconds(5)),
        "the code shows");
    office.remote.ConfirmNearbyPairing(true);
    livingRoom.remote.ConfirmNearbyPairing(true);
}

bool BothConnected(const LanDevice& livingRoom, const LanDevice& office)
{
    return LinkOf(office.State().sources, livingRoom.State().deviceId) == "connected" &&
           LinkOf(livingRoom.State().clients, office.State().deviceId) == "connected";
}

// The office Mac (picker) plays the living room's library: pairs by the
// code, then connects over WebRTC with no service and no STUN, in Local
// network only.
void LanPairAndConnect()
{
    FakeLan lan;
    LanDevice livingRoom(lan, "Living Room");
    LanDevice office(lan, "Office");
    const auto livingId = livingRoom.State().deviceId;
    const auto officeId = office.State().deviceId;
    Check(WaitUntil([&] { return office.State().mode == "local"; }, std::chrono::seconds(5)), "local network only");

    Check(WaitUntil([&] { return !office.State().nearby.empty() && !livingRoom.State().nearby.empty(); },
              std::chrono::seconds(5)),
        "each sees the other");
    Check(office.State().nearby.front().name.empty(), "no name while nobody pairs");

    office.remote.PairNearby(livingId, "play");
    Check(WaitUntil([&] { return office.State().lanPairing.stage == "failed"; }, std::chrono::seconds(5)),
        "refused while the other side's Nearby devices is closed");

    livingRoom.remote.OpenNearbyPairing();
    office.remote.OpenNearbyPairing();
    Check(WaitUntil([&] { return office.State().nearby.front().name == "Living Room"; }, std::chrono::seconds(5)),
        "names show while Nearby devices is open");

    office.remote.PairNearby(livingId, "play");
    Check(WaitUntil([&] {
        return office.State().lanPairing.stage == "comparing" && livingRoom.State().lanPairing.stage == "comparing";
    }, std::chrono::seconds(5)),
        "both show the code");
    const auto officeCode = office.State().lanPairing.code;
    Check(officeCode.size() == 6 && officeCode == livingRoom.State().lanPairing.code, "the same six digits");
    Check(livingRoom.State().lanPairing.isHost && !office.State().lanPairing.isHost, "the living room shares");

    office.remote.ConfirmNearbyPairing(true);
    livingRoom.remote.ConfirmNearbyPairing(true);
    Check(WaitUntil([&] {
        return office.State().lanPairing.stage == "paired" && livingRoom.State().lanPairing.stage == "paired";
    }, std::chrono::seconds(5)),
        "paired on both sides");

    Check(WaitUntil([&] {
        return LinkOf(office.State().sources, livingId) == "connected" &&
               LinkOf(livingRoom.State().clients, officeId) == "connected";
    }, std::chrono::seconds(30)),
        "connected without the signaling service");
    Check(office.State().signaling == "off", "the service was never used");

    office.remote.CloseNearbyPairing();
    livingRoom.remote.CloseNearbyPairing();
}

// ---- Modes ------------------------------------------------------------------------

void ModeMigration()
{
    using mango::RemoteMode;
    Check(mango::RemoteModeFromSettings(std::nullopt, true) == RemoteMode::Everywhere, "enabled: everywhere");
    Check(mango::RemoteModeFromSettings(std::nullopt, false) == RemoteMode::Off, "disabled: off");
    Check(mango::RemoteModeFromSettings(std::nullopt, std::nullopt) == RemoteMode::Off, "neither: off");
    Check(mango::RemoteModeFromSettings("local", true) == RemoteMode::Local, "the new setting wins");
    Check(mango::RemoteModeFromSettings("off", true) == RemoteMode::Off, "even when off");
    Check(mango::RemoteModeFromSettings("bogus", true) == RemoteMode::Everywhere, "an unknown mode: the old one");
    Check(mango::RemoteModeName(RemoteMode::Everywhere) == "everywhere" && mango::ParseRemoteMode("local") == RemoteMode::Local,
        "names round-trip");
}

// Off and Local network only: pairing by link is refused, without
// changing the mode or starting the service.
void ModeRefusesLinkPairing()
{
    FakeLan lan;
    for (const auto mode : {mango::RemoteMode::Off, mango::RemoteMode::Local})
    {
        LanDevice device(lan, "Refuses", mode, kUnreachableService);
        const auto name = std::string(mango::RemoteModeName(mode));
        device.remote.OpenInvite();
        const auto link = "mango://pair?s=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&d=" + device.State().deviceId;
        Check(device.remote.JoinInvite(link), "a well-formed link (" + name + ")");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto state = device.State();
        Check(state.mode == name, "the mode stays " + name);
        Check(state.signaling == "off", "the service isn't started (" + name + ")");
        Check(state.hostPairing.stage == "idle" && state.clientPairing.stage == "idle", "no pairing (" + name + ")");
    }
}

// Everywhere → Local network only: the service stops; a link opened on
// this network stays up.
void ModeLocalKeepsLocalLinks()
{
    FakeLan lan;
    LanDevice livingRoom(lan, "Living Room Everywhere", mango::RemoteMode::Everywhere, kUnreachableService);
    LanDevice office(lan, "Office Everywhere", mango::RemoteMode::Everywhere, kUnreachableService);
    Check(WaitUntil([&] { return office.State().signaling == "connecting"; }, std::chrono::seconds(5)),
        "everywhere: the service is tried");
    PairOnLan(livingRoom, office);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(30)),
        "connected on this network");

    livingRoom.remote.SetMode(mango::RemoteMode::Local);
    office.remote.SetMode(mango::RemoteMode::Local);
    Check(WaitUntil([&] { return office.State().mode == "local" && office.State().signaling == "off"; },
              std::chrono::seconds(5)),
        "local: the service stops");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    Check(BothConnected(livingRoom, office), "the local link stays");

    livingRoom.remote.CloseNearbyPairing();
    office.remote.CloseNearbyPairing();
}

// Local network only: a paired Mango that leaves the network is "not on
// this network", and is connected to again when it's back.
void ModeNotOnNetwork()
{
    FakeLan lan;
    LanDevice livingRoom(lan, "Living Room Away");
    LanDevice office(lan, "Office Away");
    const auto livingId = livingRoom.State().deviceId;
    PairOnLan(livingRoom, office);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(30)), "connected");
    livingRoom.remote.CloseNearbyPairing();
    office.remote.CloseNearbyPairing();

    livingRoom.remote.SetMode(mango::RemoteMode::Off);
    Check(WaitUntil([&] { return LinkOf(office.State().sources, livingId) == "notOnNetwork"; },
              std::chrono::seconds(30)),
        "gone: not on this network");

    livingRoom.remote.SetMode(mango::RemoteMode::Local);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(30)),
        "back: connected again");
}

// A stale record (the living room restarted on another port, the office
// still has the old one): the offer to the dead port isn't left to time
// out. The office stops trying that port, and connects as soon as the
// record catches up.
// At its launch the office reaches the living room before its announcement
// does: the living room answers on the office's connection.
void LanAnswerBeforeAnnouncement()
{
    FakeLan lan;
    LanDevice livingRoom(lan, "Living Room Early");
    LanDevice office(lan, "Office Early");
    PairOnLan(livingRoom, office);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(30)), "connected");
    livingRoom.remote.CloseNearbyPairing();
    office.remote.CloseNearbyPairing();

    lan.Hide(office.State().deviceId);
    office.remote.SetMode(mango::RemoteMode::Off);
    Check(WaitUntil([&] { return !BothConnected(livingRoom, office); }, std::chrono::seconds(10)), "gone");
    office.remote.SetMode(mango::RemoteMode::Local);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(10)),
        "connected at the first offer, not after a retry");
}

void LanStaleAddress()
{
    FakeLan lan;
    LanDevice livingRoom(lan, "Living Room Stale");
    LanDevice office(lan, "Office Stale");
    const auto livingId = livingRoom.State().deviceId;
    PairOnLan(livingRoom, office);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(30)), "connected");
    livingRoom.remote.CloseNearbyPairing();
    office.remote.CloseNearbyPairing();

    lan.PinPort(livingId, 9);
    livingRoom.remote.SetMode(mango::RemoteMode::Off);
    livingRoom.remote.SetMode(mango::RemoteMode::Local);
    Check(WaitUntil([&] { return LinkOf(office.State().sources, livingId) == "notOnNetwork"; },
              std::chrono::seconds(10)),
        "the dead port is noticed, not waited out");

    lan.Unpin(livingId);
    Check(WaitUntil([&] { return BothConnected(livingRoom, office); }, std::chrono::seconds(10)),
        "connected once the record is current");
}

// ---- Push ---------------------------------------------------------------------------

// B's session for the push tests: one TV, plays whatever it's asked unless
// busy is set.
struct FakePushPlayer final : PushPlayer
{
    std::vector<mango::RemoteReceiverTarget> Targets() override
    {
        return {{.id = "10.0.0.5:8009", .kind = "chromecast", .name = "Mum's TV", .tv = false}};
    }
    void Play(const std::string& peerId, const std::string& target, const std::string& entryId, double startSeconds,
        const TrackRequest&, std::function<void(const std::string& error)> done) override
    {
        std::lock_guard lock(mutex);
        if (busy)
        {
            done("busy");
            return;
        }
        playing = mango::remote::PushPlayback{.target = target,
            .entryId = entryId,
            .state = mango::remote::PushState::Playing,
            .positionSeconds = startSeconds,
            .durationSeconds = 100,
            .audioTrackId = 1,
            .subtitleTrackId = -1};
        pushedBy = peerId;
        done("");
    }
    void Control(const std::string&, const std::string& action, double) override
    {
        std::lock_guard lock(mutex);
        controls.push_back(action);
    }
    void SetSubtitle(const std::string&, int) override {}
    std::optional<mango::remote::PushPlayback> Playback(const std::string& peerId) override
    {
        std::lock_guard lock(mutex);
        return pushedBy == peerId ? playing : std::nullopt;
    }

    std::mutex mutex;
    bool busy = false;
    std::optional<mango::remote::PushPlayback> playing;
    std::string pushedBy;
    std::vector<std::string> controls;
};

// Sent messages by type, from the receiver's callbacks.
struct SentLog
{
    std::mutex mutex;
    std::vector<std::string> texts;

    std::vector<std::string> Of(const std::string& type)
    {
        std::lock_guard lock(mutex);
        std::vector<std::string> found;
        for (const auto& text : texts)
        {
            if (text.contains("\"type\":\"" + type + "\""))
            {
                found.push_back(text);
            }
        }
        return found;
    }
};

void RunOn(mango::SessionThread& thread, const std::function<void()>& task)
{
    std::promise<void> done;
    thread.Post([&] {
        task();
        done.set_value();
    });
    done.get_future().wait();
}

// Local signaling comes back on its last port, so the others' cached
// announcement still reaches it; a taken port isn't fatal.
void LocalServerKeepsItsPort()
{
    mango::SessionThread thread;
    const LocalSignalingServer::Callbacks callbacks{
        .onMessage = [](LocalSignalingServer::ConnectionId, const std::string&, const std::string&) { return false; },
        .onClosed = [](LocalSignalingServer::ConnectionId) {}};
    RunOn(thread, [&] {
        LocalSignalingServer first(thread, callbacks);
        Check(first.Start("127.0.0.1"), "listens");
        const auto port = first.Port();
        first.Stop();
        Check(first.Start("127.0.0.1", port) && first.Port() == port, "the same port after a restart");

        LocalSignalingServer second(thread, callbacks);
        Check(second.Start("127.0.0.1", port) && second.Port() != port, "listens though its port is taken");
        second.Stop();
        first.Stop();

        // Taken on every address, as the port search checks.
        Check(first.Start("0.0.0.0", port) && first.Port() == port, "listens on every address");
        const auto next = NetworkUtils::FindAvailablePort("testUnsetPortKey", port, 10);
        Check(next > port && next < port + 10, "the search moves to one of the next ports");
        Check(NetworkUtils::FindAvailablePort("testUnsetPortKey", port, 1) == 0,
            "and gives up after its attempts");
        first.Stop();
    });
}

void PushReceiverRules()
{
    const std::string peer(64, 'a');
    mango::SessionThread thread;
    SentLog sent;
    bool allowed = false;
    std::vector<std::string> notices;
    auto player = std::make_shared<FakePushPlayer>();
    auto receiver = std::make_unique<PushReceiver>(thread,
        PushReceiver::Callbacks{
            .send = [&](const std::string&, const std::string& text) {
                std::lock_guard lock(sent.mutex);
                sent.texts.push_back(text);
                return true;
            },
            .isAllowed = [&](const std::string&) { return allowed; },
            .onNotice = [&](const std::string& code, const std::string&, const std::string&,
                            const std::string&) { notices.push_back(code); }});
    receiver->SetPlayer(player);

    RunOn(thread, [&] { receiver->OnLinkUp(peer); });
    Check(sent.Of("receiverTargets").size() == 1 && !sent.Of("receiverTargets")[0].contains("Mum"),
        "not allowed: no targets");

    const auto request = [&](const std::string& target) {
        CastRequest message{.requestId = 7, .target = target, .fastHash = "f1", .startSeconds = 30};
        RunOn(thread, [&] { receiver->HandleMessage(peer, "castRequest", signaling::Write(message)); });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        RunOn(thread, [] {});
        const auto results = sent.Of("castRequestResult");
        return results.empty() ? std::string() : results.back();
    };

    Check(request("10.0.0.5:8009").contains("notAllowed"), "not allowed: refused");

    allowed = true;
    RunOn(thread, [&] { receiver->OnPermissionChanged(peer); });
    Check(sent.Of("receiverTargets").back().contains("Mum's TV"), "allowed: the TV is offered");

    Check(request("gone").contains("targetGone"), "a target that isn't there");

    RunOn(thread, [&] {
        receiver->HandleMessage(peer, "castControl", signaling::Write(CastControl{.target = "10.0.0.5:8009", .action = "pause"}));
    });
    Check(player->controls.empty(), "no control of a playback it didn't start");

    player->busy = true;
    Check(request("10.0.0.5:8009").contains("busy"), "busy: refused");
    Check(std::ranges::contains(notices, std::string("pushRefused")), "B is told someone tried");

    player->busy = false;
    Check(request("10.0.0.5:8009").contains("\"success\":true"), "an idle device plays it");
    Check(player->playing && player->playing->entryId == "remote:" + peer + ":f1", "as B's entry for A's file");
    Check(std::ranges::contains(notices, std::string("pushStarted")), "B is told what started");

    RunOn(thread, [&] {
        receiver->HandleMessage(peer, "castControl", signaling::Write(CastControl{.target = "10.0.0.5:8009", .action = "pause"}));
    });
    Check(player->controls.size() == 1 && player->controls[0] == "pause", "its own push is controlled");

    Check(WaitUntil([&] { return !sent.Of("castStatus").empty(); }, std::chrono::seconds(3)), "status goes to A");
    Check(sent.Of("castStatus").back().contains("\"state\":\"playing\""), "playing");

    {
        std::lock_guard lock(player->mutex);
        player->pushedBy.clear();
    }
    Check(WaitUntil([&] { return sent.Of("castStatus").back().contains("\"state\":\"idle\""); },
              std::chrono::seconds(3)),
        "taken over on B: idle once, and the push ends");

    RunOn(thread, [&] { receiver.reset(); });
    thread.Stop();
}

// A pushes to B's TV over a link opened on the network: B's player gets
// the request, and its status reaches A's device list.
void PushBetweenTwoEngines()
{
    FakeLan lan;
    LanDevice home(lan, "Home Mac");
    LanDevice mum(lan, "Mum's PC");
    auto player = std::make_shared<FakePushPlayer>();
    mum.remote.Core().SetPushPlayer(player);
    const auto homeId = home.State().deviceId;
    const auto mumId = mum.State().deviceId;

    WaitUntil([&] { return !mum.State().nearby.empty(); }, std::chrono::seconds(5));
    home.remote.OpenNearbyPairing();
    mum.remote.OpenNearbyPairing();
    WaitUntil([&] { return !mum.State().nearby.empty() && mum.State().nearby.front().pairingOpen; },
        std::chrono::seconds(5));
    mum.remote.PairNearby(homeId, "play");
    WaitUntil([&] { return home.State().lanPairing.stage == "comparing"; }, std::chrono::seconds(5));
    home.remote.ConfirmNearbyPairing(true);
    mum.remote.ConfirmNearbyPairing(true);
    Check(WaitUntil([&] { return LinkOf(home.State().clients, mumId) == "connected"; }, std::chrono::seconds(30)),
        "Mum's PC plays the home library");

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    Check(home.remote.Core().Targets().All().empty(), "no targets until Mum's PC allows it");

    mum.remote.SetPushAllowed(homeId, true);
    Check(WaitUntil([&] { return home.remote.Core().Targets().All().size() == 1; }, std::chrono::seconds(5)),
        "allowed: its TV shows on the home Mac");
    Check(WaitUntil([&] {
        const auto clients = home.State().clients;
        return !clients.empty() && !clients.front().receiverTargets.empty();
    }, std::chrono::seconds(3)),
        "and in the state");

    const auto result = home.remote.Core().Push().Request(mumId, "10.0.0.5:8009", "movie1", 12, {});
    Check(result.success, "the push plays");
    Check(player->playing && player->playing->entryId == "remote:" + homeId + ":movie1" &&
              player->playing->positionSeconds == 12,
        "Mum's PC plays the home file from where asked");
    Check(WaitUntil([&] {
        const auto status = home.remote.Core().Targets().Status(mumId, "10.0.0.5:8009");
        return status && status->state == mango::remote::PushState::Playing && status->fastHash == "movie1";
    }, std::chrono::seconds(5)),
        "its status reaches the home Mac");

    home.remote.Core().Push().Control(mumId, "10.0.0.5:8009", "pause", 0);
    Check(WaitUntil([&] {
        std::lock_guard lock(player->mutex);
        return !player->controls.empty();
    }, std::chrono::seconds(3)),
        "and its controls reach Mum's PC");

    home.remote.CloseNearbyPairing();
    mum.remote.CloseNearbyPairing();
}

}  // namespace

std::vector<TestCase> LanRemoteTestCases()
{
    return {
        {"direct path: hosts", DirectPathHosts},
        {"direct path: subnets", DirectPathSubnets},
        {"direct path: choice", DirectPathChoice},
        {"lan pairing: proof", LanPairingProofBasics},
        {"lan pairing: matching codes", LanPairingMatchingCodes},
        {"lan pairing: share direction", LanPairingShareDirection},
        {"lan pairing: broken commitment", LanPairingBrokenCommitment},
        {"lan pairing: mismatched deviceId", LanPairingMismatchedDeviceId},
        {"lan pairing: cancel", LanPairingCancel},
        {"lan pairing: throttle", PairingThrottleLimits},
        {"signal path: choice", SignalPathChoice},
        {"lan: pair and connect two engines without the service", LanPairAndConnect},
        {"remote mode: migration", ModeMigration},
        {"remote mode: link pairing refused outside everywhere", ModeRefusesLinkPairing},
        {"remote mode: local keeps local links", ModeLocalKeepsLocalLinks},
        {"remote mode: not on this network", ModeNotOnNetwork},
        {"lan: a stale address isn't waited out", LanStaleAddress},
        {"lan: local signaling keeps its port", LocalServerKeepsItsPort},
        {"lan: answer before the announcement", LanAnswerBeforeAnnouncement},
        {"push: receiver rules", PushReceiverRules},
        {"push: between two engines", PushBetweenTwoEngines},
    };
}
