#include "commands/RemoteCommands.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

#include "console/ConsoleText.hpp"

namespace mango::cli
{

namespace
{

using namespace std::chrono_literals;

// The service answers within a second; connecting can take a few.
constexpr auto kInviteWait = 20s;
constexpr auto kPingWait = 5s;
constexpr auto kCommandWait = 2s;

std::string Lowercase(std::string text)
{
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string LinkText(const mango::RemotePeerState& peer)
{
    if (peer.link == "peerNeedsUpdate")
    {
        return peer.name + " needs an update";
    }
    if (peer.link == "updateRequired")
    {
        return "update Mango to connect";
    }
    if (peer.link == "notOnNetwork")
    {
        return "not on this network";
    }
    if (peer.link == "connected" && peer.pingMs)
    {
        return std::format("connected, Mango {}, ping {} ms", peer.peerAppVersion, *peer.pingMs);
    }
    if (peer.link == "connected")
    {
        return std::format("connected, Mango {}", peer.peerAppVersion);
    }
    return peer.link;
}

std::string LibraryText(const mango::RemotePeerState& peer)
{
    if (peer.library == "none")
    {
        return {};
    }
    if (peer.library == "ready")
    {
        return std::format("  library: {} videos (`movies` lists them)", peer.libraryCount);
    }
    return "  library: " + peer.library;
}

// Which list a command works on: the host's clients or the client's
// sources.
enum class Side
{
    Clients,
    Sources,
};

const std::vector<mango::RemotePeerState>& PeersOf(const mango::RemoteState& state, Side side)
{
    return side == Side::Clients ? state.clients : state.sources;
}

void PrintPeers(Output& out, const std::string& title, const std::vector<mango::RemotePeerState>& peers, const std::string& empty)
{
    out.Print("  {}", title);
    if (peers.empty())
    {
        out.Print("    {}", empty);
        return;
    }
    for (std::size_t i = 0; i < peers.size(); ++i)
    {
        const auto& peer = peers[i];
        out.Print("    {}. {} ({})  [{}]{}{}", i + 1, peer.name, peer.deviceId.substr(0, 8), LinkText(peer),
            LibraryText(peer), peer.pushAllowed ? "  may play here" : "");
    }
}

void PrintPairing(Output& out, const std::string& label, const mango::RemotePairingState& pairing)
{
    if (pairing.stage != "idle")
    {
        out.Print("  {} {}{}", label, pairing.stage, pairing.link.empty() ? "" : "  " + pairing.link);
    }
}

// Pairing by link goes through the signaling service: it needs remote
// streaming everywhere, and the service's URL.
bool ReportCantPairByLink(Output& out, const mango::RemoteState& state)
{
    if (state.mode == "off")
    {
        out.Print("Remote streaming is off. Run `remote on` first.");
        return true;
    }
    if (state.mode != "everywhere")
    {
        out.Print("Pairing by link needs remote streaming everywhere. Run `remote on` first.\n"
                  "On this network, `nearby` pairs without it.");
        return true;
    }
    if (state.signalingConfigured)
    {
        return false;
    }
    out.Print("No signaling service is set, so pairing can't work. Add\n\n"
              "  \"remoteSignalingUrl\": \"wss://<your service>/v1\"\n\n"
              "to settings.json in Mango's data folder, then restart Mango.");
    return true;
}

std::string ModeText(const mango::RemoteState& state)
{
    if (state.mode == "local")
    {
        return "local network only";
    }
    if (state.mode != "everywhere")
    {
        return "off";
    }
    return std::format("on   (signaling: {})", state.signalingConfigured ? state.signaling : "not set, see `pair`");
}

// `remote on` is Everywhere; `everywhere` is taken too.
std::optional<mango::RemoteMode> ParseModeArgument(const std::string& text)
{
    const auto lower = Lowercase(text);
    return lower == "on" ? mango::RemoteMode::Everywhere : mango::ParseRemoteMode(lower);
}

std::string_view ModeDone(mango::RemoteMode mode)
{
    switch (mode)
    {
        case mango::RemoteMode::Local: return "Remote streaming on the local network only.";
        case mango::RemoteMode::Everywhere: return "Remote streaming on.";
        case mango::RemoteMode::Off: break;
    }
    return "Remote streaming off.";
}

void PrintState(Output& out, const mango::RemoteState& state)
{
    if (!state.available)
    {
        out.Print("Remote streaming is unavailable: this device's key couldn't be made (see the log).");
        return;
    }
    out.Print("  remote    {}", ModeText(state));

    out.Print("  clients   {}", state.streamingAllowed ? "allowed" : "blocked (clients can't connect)");
    out.Print("  name      {}", state.deviceName);
    out.Print("  device    {}", state.deviceId);
    PrintPairing(out, "inviting ", state.hostPairing);
    PrintPairing(out, "joining  ", state.clientPairing);
    PrintPeers(out, "My clients (play this library on their TVs):", state.clients,
        "None. `pair` shows a link to `join` on the other computer.");
    PrintPeers(out, "My sources (their libraries play here):", state.sources,
        "None. `join <link>` with the link `pair` shows there.");
}

// A device in one list by its number in `remote`, its name, or the start
// of its id.
std::optional<mango::RemotePeerState> FindPeer(Output& out, const RemoteWatcher& watcher, Side side, const std::string& text)
{
    const auto peers = PeersOf(watcher.State(), side);
    if (const auto number = ParseInt(text); number && *number >= 1 && *number <= static_cast<int>(peers.size()))
    {
        return peers[static_cast<std::size_t>(*number - 1)];
    }

    const auto wanted = Lowercase(text);
    const auto found = std::ranges::find_if(peers, [&](const mango::RemotePeerState& peer) {
        return Lowercase(peer.name) == wanted || (wanted.size() >= 4 && peer.deviceId.starts_with(wanted));
    });
    if (found == peers.end())
    {
        out.Print("No {} {}. `remote` lists them.", side == Side::Clients ? "client" : "source", text);
        return std::nullopt;
    }
    return *found;
}

std::optional<mango::RemotePeerState> FindPeerById(const RemoteWatcher& watcher, Side side, const std::string& deviceId)
{
    const auto peers = PeersOf(watcher.State(), side);
    const auto found = std::ranges::find(peers, deviceId, &mango::RemotePeerState::deviceId);
    return found != peers.end() ? std::optional(*found) : std::nullopt;
}

std::optional<mango::RemotePeerState> PeerArgument(Output& out, const RemoteWatcher& watcher, Side side, const Args& args,
    const std::string& command)
{
    if (args.size() != 1)
    {
        out.Print("Usage: {} <device>  (a number from `remote`, a name or the start of an id)", command);
        return std::nullopt;
    }
    return FindPeer(out, watcher, side, args[0]);
}

void Remote(Output& out, RemoteWatcher& watcher, const Args& args)
{
    auto& remote = watcher.Remote();
    if (args.empty())
    {
        PrintState(out, watcher.State());
        return;
    }

    if (args[0] == "name" && args.size() >= 2)
    {
        std::string name = args[1];
        for (std::size_t i = 2; i < args.size(); ++i)
        {
            name += " " + args[i];
        }
        remote.SetDeviceName(name);
        out.Print("Paired devices will see this one as \"{}\" from the next pairing.", name);
        return;
    }

    if (args[0] == "allow" && args.size() == 2)
    {
        if (const auto allowed = ParseBool(args[1]))
        {
            remote.SetStreamingAllowed(*allowed);
            out.Print("Clients {} connect to this one.", *allowed ? "can" : "can't");
            return;
        }
    }

    const auto mode = args.size() == 1 ? ParseModeArgument(args[0]) : std::nullopt;
    if (!mode)
    {
        out.Print("Usage: remote [off|local|on | allow on|off | name <name>]");
        return;
    }
    remote.SetMode(*mode);
    out.Print("{}", ModeDone(*mode));
}

void Pair(Output& out, RemoteWatcher& watcher)
{
    if (ReportCantPairByLink(out, watcher.State()))
    {
        return;
    }
    watcher.Remote().OpenInvite();
    out.Print("Opening an invite ...");

    const bool opened = watcher.WaitUntil([&] { return !watcher.State().hostPairing.link.empty(); }, kInviteWait);
    const auto state = watcher.State();
    if (!opened)
    {
        out.Print("No invite: {}.", state.signaling == "ready" ? "the service didn't answer"
                                                                  : "can't reach the signaling service");
        return;
    }
    out.Print("On the other computer, run:\n\n  join {}\n\nThe invite works once, for 10 minutes. That "
                 "computer becomes a client: it plays this library on its TV.",
        state.hostPairing.link);
}

void Join(Output& out, RemoteWatcher& watcher, const Args& args)
{
    if (ReportCantPairByLink(out, watcher.State()))
    {
        return;
    }
    if (args.size() != 1 || !watcher.Remote().JoinInvite(args[0]))
    {
        out.Print("Usage: join mango://pair?s=...&d=...  (the link `pair` shows on the other computer)");
        return;
    }
    out.Print("Joining ...");
}

void Ping(Output& out, RemoteWatcher& watcher, Side side, const mango::RemotePeerState& peer)
{
    if (peer.link != "connected")
    {
        out.Print("{} isn't connected ({}).", peer.name, LinkText(peer));
        return;
    }

    const auto before = peer.pingMs;
    if (side == Side::Clients)
    {
        watcher.Remote().PingClient(peer.deviceId);
    }
    else
    {
        watcher.Remote().PingSource(peer.deviceId);
    }
    const auto current = [&] {
        const auto found = FindPeerById(watcher, side, peer.deviceId);
        return found ? found->pingMs : std::nullopt;
    };

    // The same round trip twice would look unchanged: good enough here.
    if (watcher.WaitUntil([&] { return current() && current() != before; }, kPingWait) || current())
    {
        out.Print("{}: {} ms", peer.name, *current());
        return;
    }
    out.Print("{} didn't answer.", peer.name);
}

void Remove(Output& out, RemoteWatcher& watcher, Side side, const Args& args)
{
    const auto command = side == Side::Clients ? "remove-client" : "remove-source";
    const auto peer = PeerArgument(out, watcher, side, args, command);
    if (!peer)
    {
        return;
    }
    if (side == Side::Clients)
    {
        watcher.Remote().RemoveClient(peer->deviceId);
    }
    else
    {
        watcher.Remote().RemoveSource(peer->deviceId);
    }
    watcher.WaitUntil([&] { return !FindPeerById(watcher, side, peer->deviceId); }, kCommandWait);
    out.Print("Removed {} from your {}.", peer->name, side == Side::Clients ? "clients" : "sources");
}

// On a headless B: whether a source may play on this device's TVs.
void AllowPush(Output& out, RemoteWatcher& watcher, const Args& args)
{
    const auto allowed = args.size() == 2 ? ParseBool(args[1]) : std::nullopt;
    if (!allowed)
    {
        out.Print("Usage: allow-push <source> on|off");
        return;
    }
    const auto peer = FindPeer(out, watcher, Side::Sources, args[0]);
    if (!peer)
    {
        return;
    }
    watcher.Remote().SetPushAllowed(peer->deviceId, *allowed);
    out.Print("{} {} play videos on this device's TVs.", peer->name, *allowed ? "can" : "can't");
}

void RegisterSourceCommands(CommandTable& table, CommandContext& context)
{
    auto& watcher = context.remote;
    table.Add({"allow-push", "<source> on|off", "Let a source play videos on this device's TVs",
        [&context, &watcher](const Args& args) { AllowPush(context.out(), watcher, args); }});
    table.Add({"connect", "<source>", "Connect to a source now",
        [&context, &watcher](const Args& args) {
            if (const auto peer = PeerArgument(context.out(), watcher, Side::Sources, args, "connect"))
            {
                watcher.Remote().ConnectSource(peer->deviceId);
                context.out().Print("Connecting to {} ...", peer->name);
            }
        }});
    table.Add({"disconnect", "<source>", "Close the link to a source",
        [&context, &watcher](const Args& args) {
            if (const auto peer = PeerArgument(context.out(), watcher, Side::Sources, args, "disconnect"))
            {
                watcher.Remote().DisconnectSource(peer->deviceId);
            }
        }});
    table.Add({"refresh-remote", "<source>", "Load a source's library again",
        [&context, &watcher](const Args& args) {
            if (const auto peer = PeerArgument(context.out(), watcher, Side::Sources, args, "refresh-remote"))
            {
                watcher.Remote().RefreshLibrary(peer->deviceId);
                context.out().Print("Loading the library of {} ...", peer->name);
            }
        }});
}

void RegisterPeerCommands(CommandTable& table, CommandContext& context, Side side)
{
    auto& watcher = context.remote;
    const bool clients = side == Side::Clients;
    table.Add({clients ? "remove-client" : "remove-source", clients ? "<client>" : "<source>",
        clients ? "Stop a client from playing this library" : "Forget a source and its library",
        [&context, &watcher, side](const Args& args) { Remove(context.out(), watcher, side, args); }});
    table.Add({clients ? "ping-client" : "ping-source", clients ? "<client>" : "<source>",
        clients ? "Round trip over the link to a client" : "Round trip over the link to a source",
        [&context, &watcher, side](const Args& args) {
            const auto command = side == Side::Clients ? "ping-client" : "ping-source";
            if (const auto peer = PeerArgument(context.out(), watcher, side, args, command))
            {
                Ping(context.out(), watcher, side, *peer);
            }
        }});
}

}  // namespace

void RegisterRemoteCommands(CommandTable& table, CommandContext& context)
{
    auto& watcher = context.remote;

    table.Add({"remote", "[off|local|on | allow on|off | name <name>]",
        "Remote streaming: status, off/local network only/on, client connections, this device's name",
        [&context, &watcher](const Args& args) { Remote(context.out(), watcher, args); }});
    table.Add({"pair", "", "Let another Mango play this library: shows a link to `join` there",
        [&context, &watcher](const Args&) { Pair(context.out(), watcher); }});
    table.Add({"join", "<link>", "Play the library of the Mango that showed this link",
        [&context, &watcher](const Args& args) { Join(context.out(), watcher, args); }});
    RegisterPeerCommands(table, context, Side::Clients);
    RegisterPeerCommands(table, context, Side::Sources);
    RegisterSourceCommands(table, context);
}

}  // namespace mango::cli
