#pragma once

#include <optional>
#include <string>
#include <string_view>

// Who started a stream: each owner has at most one stream at a time, and
// starting another replaces only that owner's (see StreamManager).
//
// key: "app" (this Mango's own app, through its session: the apps, the
// CLI, pushes from paired Mangos), "remote:<peerId>" (a paired Mango
// playing this library on its own TV) or "dlna:<TV's IP>" (a DLNA TV
// browsing Mango).
struct StreamOwner
{
    std::string key = "app";

    [[nodiscard]] static StreamOwner App() { return {}; }
    [[nodiscard]] static StreamOwner Remote(const std::string& peerId) { return {std::string(kRemotePrefix) + peerId}; }
    [[nodiscard]] static StreamOwner Dlna(const std::string& ip) { return {"dlna:" + ip}; }

    // The peer of a Remote owner; std::nullopt for any other.
    [[nodiscard]] std::optional<std::string> PeerId() const
    {
        return key.starts_with(kRemotePrefix) ? std::optional(key.substr(kRemotePrefix.size())) : std::nullopt;
    }

    auto operator<=>(const StreamOwner&) const = default;

   private:
    static constexpr std::string_view kRemotePrefix = "remote:";
};
