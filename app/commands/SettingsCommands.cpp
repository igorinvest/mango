#include "commands/SettingsCommands.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "console/ConsoleText.hpp"

namespace mango::cli
{

namespace
{

constexpr std::array<std::string_view, 3> kPresets{"720p", "1080p", "4k"};
constexpr std::array<std::string_view, 3> kModes{"automatic", "forceCopy", "forceDecode"};

// The device list's search switches: the setting's name here, and its kind
// (Session::SetDeviceKindEnabled). The console has no player of its own.
struct DeviceSearchSetting
{
    std::string_view name;
    std::string_view kind;
};
constexpr std::array<DeviceSearchSetting, 2> kDeviceSearches{{{"chromecasts", "chromecast"}, {"dlnatvs", "dlna"}}};

std::string_view OnOff(bool on) { return on ? "on" : "off"; }

// "streaming": the port opens only for a stream; "always": open while the
// engine runs.
std::string_view ListenMode(const mango::Engine& engine)
{
    return engine.GetListenOnlyWhileStreaming() ? "streaming" : "always";
}

mango::SettingsState Settings(const CommandContext& context)
{
    return context.watcher.Read<mango::SettingsState>();
}

}  // namespace

void PrintSettings(const CommandContext& context, Output& out)
{
    const auto& engine = context.engine;
    out.Print("  quality   {}   (720p, 1080p, 4k)", engine.GetEncodingPreset());
    out.Print("  mode      {}   (automatic, forceCopy, forceDecode)", engine.GetVideoTranscodeMode());
    out.Print("  listen    {}   (streaming: port open only while streaming, always)", ListenMode(engine));
    const auto settings = Settings(context);
    out.Print("  onevideo  {}   (on, off: a new video stops every other, a paired Mango's too)",
        OnOff(settings.oneStreamAtATime));
    out.Print("  skip      {}   (on, off: skip the intro and end credits episodes of a folder share)",
        OnOff(settings.skipIntrosAndCredits));
    out.Print("  dlna      {}   (on, off: share the library with TVs over DLNA)", OnOff(settings.dlnaServerEnabled));
    out.Print("  chromecasts {} (on, off: look for Chromecasts to play on)", OnOff(settings.searchChromecast));
    out.Print("  dlnatvs   {}   (on, off: look for DLNA TVs to play on)", OnOff(settings.searchDlna));
    out.Print("  debuglog  {}   (on, off: debug lines in the log, from the next launch)", OnOff(settings.logDebug));
}

namespace
{

// "chromecasts" or "dlnatvs": the device kind it switches, else nullptr.
const DeviceSearchSetting* FindDeviceSearch(const std::string& name)
{
    const auto it = std::ranges::find(kDeviceSearches, name, &DeviceSearchSetting::name);
    return it != kDeviceSearches.end() ? &*it : nullptr;
}

bool SetDeviceSearch(CommandContext& context, const DeviceSearchSetting& setting, const std::string& value)
{
    const auto enabled = ParseBool(value);
    if (!enabled)
    {
        return false;
    }
    context.session().SetDeviceKindEnabled(std::string(setting.kind), *enabled);
    return true;
}

bool SetQuality(mango::Engine& engine, const std::string& value)
{
    if (!std::ranges::contains(kPresets, value))
    {
        return false;
    }
    engine.SetEncodingPreset(value);
    return true;
}

bool SetMode(mango::Engine& engine, const std::string& value)
{
    if (!std::ranges::contains(kModes, value))
    {
        return false;
    }
    engine.SetVideoTranscodeMode(value);
    return true;
}

bool SetListen(mango::Engine& engine, const std::string& value)
{
    if (value != "streaming" && value != "always")
    {
        return false;
    }
    engine.SetListenOnlyWhileStreaming(value == "streaming");
    return true;
}

bool SetDlna(CommandContext& context, const std::string& value)
{
    const auto enabled = ParseBool(value);
    if (!enabled)
    {
        return false;
    }
    context.session().SetDlnaServerEnabled(*enabled);
    return true;
}

bool SetOneVideo(CommandContext& context, const std::string& value)
{
    const auto enabled = ParseBool(value);
    if (!enabled)
    {
        return false;
    }
    context.session().SetOneStreamAtATime(*enabled);
    return true;
}

bool SetSkip(CommandContext& context, const std::string& value)
{
    const auto enabled = ParseBool(value);
    if (!enabled)
    {
        return false;
    }
    context.session().SetSkipIntrosAndCredits(*enabled);
    return true;
}

bool SetDebugLog(CommandContext& context, const std::string& value)
{
    const auto enabled = ParseBool(value);
    if (!enabled)
    {
        return false;
    }
    context.session().SetLogDebug(*enabled);
    return true;
}

void Set(CommandContext& context, const Args& args)
{
    if (args.size() != 2)
    {
        context.out().Print(
            "Usage: set quality|mode|listen|onevideo|skip|dlna|chromecasts|dlnatvs|debuglog <value>  (`settings` shows the "
            "values)");
        return;
    }

    auto& engine = context.engine;
    const auto& name = args[0];
    const auto& value = args[1];
    if (name == "debuglog")
    {
        context.out().Print("{}", SetDebugLog(context, value) ? "Saved. Applies at the next launch." : "Unknown value.");
        return;
    }
    if (name == "onevideo")
    {
        context.out().Print("{}", SetOneVideo(context, value) ? "Saved. Applies to the next stream." : "Unknown value.");
        return;
    }
    if (name == "skip")
    {
        context.out().Print("{}", SetSkip(context, value) ? "Saved. Applies now." : "Unknown value.");
        return;
    }
    if (name == "dlna")
    {
        context.out().Print("{}", SetDlna(context, value) ? "Saved. Applies now." : "Unknown value.");
        return;
    }
    if (const auto* search = FindDeviceSearch(name))
    {
        context.out().Print("{}", SetDeviceSearch(context, *search, value) ? "Saved. Applies now." : "Unknown value.");
        return;
    }
    if (name == "listen")
    {
        context.out().Print("{}", SetListen(engine, value) ? "Saved. Applies now." : "Unknown value.");
        return;
    }

    const bool applied = name == "quality" ? SetQuality(engine, value)
                         : name == "mode"  ? SetMode(engine, value)
                                           : false;
    context.out().Print("{}", applied ? "Saved. Applies to the next stream." : "Unknown setting or value.");
}

}  // namespace

void RegisterSettingsCommands(CommandTable& table, CommandContext& context)
{
    table.Add({"settings", "", "Show settings",
        [&context](const Args&) { PrintSettings(context, context.out()); }});
    table.Add({"set", "<name> <value>", "Change a setting",
        [&context](const Args& args) { Set(context, args); }});
}

}  // namespace mango::cli
