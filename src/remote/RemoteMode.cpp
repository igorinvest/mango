#include "RemoteMode.hpp"

namespace mango
{

std::string_view RemoteModeName(RemoteMode mode)
{
    switch (mode)
    {
        case RemoteMode::Local: return "local";
        case RemoteMode::Everywhere: return "everywhere";
        case RemoteMode::Off: break;
    }
    return "off";
}

std::optional<RemoteMode> ParseRemoteMode(std::string_view name)
{
    for (const auto mode : {RemoteMode::Off, RemoteMode::Local, RemoteMode::Everywhere})
    {
        if (name == RemoteModeName(mode))
        {
            return mode;
        }
    }
    return std::nullopt;
}

RemoteMode RemoteModeFromSettings(const std::optional<std::string>& savedMode, const std::optional<bool>& legacyEnabled)
{
    if (savedMode)
    {
        if (const auto mode = ParseRemoteMode(*savedMode))
        {
            return *mode;
        }
    }
    return legacyEnabled.value_or(false) ? RemoteMode::Everywhere : RemoteMode::Off;
}

}  // namespace mango
