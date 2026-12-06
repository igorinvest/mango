#include "commands/NearbyCommands.hpp"

#include <algorithm>
#include <cctype>

#include "console/ConsoleText.hpp"

namespace mango::cli
{

namespace
{

using namespace std::chrono_literals;

// The other side answers within a second on the same network.
constexpr auto kCodeWait = 10s;
// Long enough for the other user to press Pair.
constexpr auto kConfirmWait = 60s;
constexpr auto kListWait = 3s;

std::string Lowercase(std::string text)
{
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string KindText(const std::string& kind)
{
    if (kind == "mac") return "Mac";
    if (kind == "pc") return "PC";
    if (kind == "linux") return "Linux";
    if (kind == "tv") return "TV";
    return kind.empty() ? "Mango" : kind;
}

std::string PairedText(const std::string& paired)
{
    if (paired == "client") return ", plays this library";
    if (paired == "source") return ", its library plays here";
    if (paired == "both") return ", paired both ways";
    return "";
}

std::string FailureText(const std::string& error)
{
    if (error == "peerCancelled") return "the other Mango cancelled it, or its Nearby devices isn't open (run `nearby` there).";
    if (error == "timeout") return "nobody confirmed in time.";
    if (error == "unreachable") return "the other Mango can't be reached on this network.";
    if (error == "cancelled") return "cancelled.";
    return "the codes didn't match or pairing was cancelled.";
}

void PrintNearby(Output& out, const mango::RemoteState& state)
{
    if (state.nearby.empty())
    {
        out.Print("No other Mango on this network yet. Open Nearby devices on it (or run `nearby` there).");
        return;
    }
    out.Print("  Mangos on this network:");
    for (std::size_t i = 0; i < state.nearby.size(); ++i)
    {
        const auto& device = state.nearby[i];
        out.Print("    {}. {} ({}, {}){}", i + 1, device.name.empty() ? "(no name yet)" : device.name,
            KindText(device.kind), device.deviceId.substr(0, 8), PairedText(device.paired));
    }
}

// By its number in `nearby`, its name, or the start of its id.
std::optional<mango::RemoteNearbyDevice> FindNearby(Output& out, const mango::RemoteState& state, const std::string& text)
{
    if (const auto number = ParseInt(text); number && *number >= 1 && *number <= static_cast<int>(state.nearby.size()))
    {
        return state.nearby[static_cast<std::size_t>(*number - 1)];
    }
    const auto wanted = Lowercase(text);
    const auto found = std::ranges::find_if(state.nearby, [&](const mango::RemoteNearbyDevice& device) {
        return (!device.name.empty() && Lowercase(device.name) == wanted) ||
               (wanted.size() >= 4 && device.deviceId.starts_with(wanted));
    });
    if (found == state.nearby.end())
    {
        out.Print("No Mango {} nearby. `nearby` lists them.", text);
        return std::nullopt;
    }
    return *found;
}

void Nearby(Output& out, RemoteWatcher& watcher, const Args& args)
{
    if (!args.empty() && args[0] == "close")
    {
        watcher.Remote().CloseNearbyPairing();
        out.Print("Nearby devices closed: this Mango no longer takes pairing requests.");
        return;
    }
    if (watcher.State().mode == "off")
    {
        out.Print("Remote streaming is off: `remote local` or `remote on` first.");
        return;
    }
    watcher.Remote().OpenNearbyPairing();
    watcher.WaitUntil([&] { return !watcher.State().nearby.empty(); }, kListWait);
    PrintNearby(out, watcher.State());
    out.Print("Other Mangos can pair with this one while Nearby devices is open (`nearby close` ends it).\n"
              "`pair-nearby <device> [--play|--share]` pairs with one.");
}

// --play (default): this Mango plays the other's library. --share: the
// other plays this one's.
void PairNearby(Output& out, RemoteWatcher& watcher, const Args& args)
{
    if (args.empty() || args.size() > 2 || (args.size() == 2 && args[1] != "--play" && args[1] != "--share"))
    {
        out.Print("Usage: pair-nearby <device> [--play|--share]  (a number from `nearby`, a name or the start of an id)");
        return;
    }
    watcher.Remote().OpenNearbyPairing();
    const auto device = FindNearby(out, watcher.State(), args[0]);
    if (!device)
    {
        return;
    }
    const bool share = args.size() == 2 && args[1] == "--share";
    watcher.Remote().PairNearby(device->deviceId, share ? "share" : "play");
    out.Print("Pairing with {} ...", device->name.empty() ? device->deviceId.substr(0, 8) : device->name);

    const auto settled = [&] {
        const auto stage = watcher.State().lanPairing.stage;
        return stage == "comparing" || stage == "failed";
    };
    watcher.WaitUntil(settled, kCodeWait);
    const auto pairing = watcher.State().lanPairing;
    if (pairing.stage != "comparing")
    {
        out.Print("Pairing didn't start: {}", FailureText(pairing.error.empty() ? "unreachable" : pairing.error));
        return;
    }
    out.Print("Code: {}\nCheck that {} shows the same code, then type `confirm` (or `cancel`). {}", pairing.code,
        pairing.peerName.empty() ? "the other Mango" : pairing.peerName,
        share ? "It will play this library." : "Its library will play here.");
}

void Confirm(Output& out, RemoteWatcher& watcher, bool accept)
{
    const auto before = watcher.State().lanPairing;
    if (before.stage != "comparing")
    {
        out.Print("No pairing code to {} right now.", accept ? "confirm" : "cancel");
        return;
    }
    watcher.Remote().ConfirmNearbyPairing(accept);
    if (!accept)
    {
        out.Print("Pairing cancelled.");
        return;
    }

    out.Print("Waiting for {} to confirm ...", before.peerName.empty() ? "the other Mango" : before.peerName);
    watcher.WaitUntil([&] {
        const auto stage = watcher.State().lanPairing.stage;
        return stage == "paired" || stage == "failed";
    }, kConfirmWait);
    const auto after = watcher.State().lanPairing;
    if (after.stage == "paired")
    {
        out.Print("Paired with {}. {}", after.peerName, after.isHost ? "It plays this library now."
                                                                     : "Its library plays here (`movies`).");
        return;
    }
    out.Print("Pairing didn't finish: {}", FailureText(after.stage == "failed" ? after.error : "timeout"));
}

}  // namespace

void RegisterNearbyCommands(CommandTable& table, CommandContext& context)
{
    auto& watcher = context.remote;
    table.Add({"nearby", "[close]", "Mangos on this network; while open, they can pair with this one",
        [&context, &watcher](const Args& args) { Nearby(context.out(), watcher, args); }});
    table.Add({"pair-nearby", "<device> [--play|--share]",
        "Pair with a nearby Mango by a code both show (--play: its library plays here)",
        [&context, &watcher](const Args& args) { PairNearby(context.out(), watcher, args); }});
    table.Add({"confirm", "", "The pairing code matches: pair",
        [&context, &watcher](const Args&) { Confirm(context.out(), watcher, true); }});
    table.Add({"cancel", "", "The pairing code doesn't match: cancel",
        [&context, &watcher](const Args&) { Confirm(context.out(), watcher, false); }});
}

}  // namespace mango::cli
