#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mango
{

// What remote streaming uses. Off: nothing. Local: the local network only
// (mDNS, local signaling, nearby pairing); nothing leaves it. Everywhere:
// the local network and the signaling service.
enum class RemoteMode
{
    Off,
    Local,
    Everywhere,
};

// "off", "local" or "everywhere": the setting's and the state's spelling.
[[nodiscard]] std::string_view RemoteModeName(RemoteMode mode);

// std::nullopt when name isn't one of RemoteModeName's.
[[nodiscard]] std::optional<RemoteMode> ParseRemoteMode(std::string_view name);

// The saved mode: "remoteStreamingMode" when it's set and valid, else the
// older "remoteStreamingEnabled" (true: Everywhere), else Off.
[[nodiscard]] RemoteMode RemoteModeFromSettings(
    const std::optional<std::string>& savedMode, const std::optional<bool>& legacyEnabled);

// The local network runs (Local and Everywhere).
[[nodiscard]] inline bool UsesLocalNetwork(RemoteMode mode) { return mode != RemoteMode::Off; }

// The signaling service runs (Everywhere only).
[[nodiscard]] inline bool UsesService(RemoteMode mode) { return mode == RemoteMode::Everywhere; }

}  // namespace mango
