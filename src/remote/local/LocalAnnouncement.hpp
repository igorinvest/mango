#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mango::remote
{

// What a Mango announces about itself as _mango._tcp (see
// docs/scope/local-pairing-scope.md, section 1). name is set only while
// "Nearby devices" is open on some device (pairingOpen on this one or one
// it sees), so a café's network doesn't learn "Igor's MacBook".
struct LocalAnnouncement
{
    static constexpr auto kServiceType = "_mango._tcp";
    static constexpr int kVersion = 1;

    std::string deviceId;
    int version = kVersion;
    // "source" (it shares a library), "client", "tv", or several joined by
    // ",".
    std::string role;
    // "mac", "pc", "linux" or "tv".
    std::string kind;
    std::string name;
    bool pairingOpen = false;
    std::uint16_t port = 0;

    // The TXT record's keys and values: id, v, role, kind, and name and
    // pair only when set.
    [[nodiscard]] std::map<std::string, std::string> Txt() const;

    // std::nullopt without a 64-character id.
    [[nodiscard]] static std::optional<LocalAnnouncement> FromTxt(
        const std::map<std::string, std::string>& txt, std::uint16_t port);

    // The service instance's name: "mango-" and the id's first 16
    // characters, unique on the network and saying nothing about the user.
    [[nodiscard]] std::string InstanceName() const;

    bool operator==(const LocalAnnouncement&) const = default;
};

// A Mango another device announced, where its local signaling listens.
struct NearbyMango
{
    LocalAnnouncement announced;
    std::string address;  // IPv4

    bool operator==(const NearbyMango&) const = default;
};

}  // namespace mango::remote
