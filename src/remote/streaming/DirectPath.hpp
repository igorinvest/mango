#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../../server/NetworkInterfaces.hpp"

namespace mango::remote
{

// B's choice, for a stream a peer (A) started, between handing the TV A's
// own address (direct) and B's /remote/<peerId> relay. Direct only when A
// offered an address, it's on one of B's own subnets (or the peer was seen
// on this network), and a GET of the stream's direct-probe.txt there
// returns the value A sent over the authenticated link: that proves B
// reached A's current stream, not another device at the same private
// address on another network. See docs/scope/direct-lan-playback-scope.md.
//
// Pure apart from the one HTTP request, which goes through Fetch.
class DirectPath
{
   public:
    static constexpr std::chrono::milliseconds kProbeTimeout{1500};
    static constexpr auto kProbeFile = "direct-probe.txt";

    // A GET of serverUrl + path: the body on a 200, std::nullopt for
    // anything else (no answer within timeout included).
    using Fetch = std::function<std::optional<std::string>(
        const std::string& serverUrl, const std::string& path, std::chrono::milliseconds timeout)>;

    // What A's initiateResult offered.
    struct Offer
    {
        std::string directUrl;
        std::string streamId;
        std::string probe;
    };

    struct Inputs
    {
        // The remoteDirectPlayback setting.
        bool enabled = true;
        // This peer and TV fell back to the relay earlier in this session.
        bool failedBefore = false;
        // The peer was seen on this network (mDNS): skips the subnet check.
        bool seenNearby = false;
        std::vector<NetworkInterface> interfaces;
    };

    struct Choice
    {
        bool direct = false;
        // Why, for the log: "probe matched", "no direct address", ...
        std::string reason;
    };

    [[nodiscard]] static Choice Choose(const Offer& offer, const Inputs& inputs, const Fetch& fetch);

    // The IPv4 address of "http://<ip>:<port>"; std::nullopt otherwise.
    [[nodiscard]] static std::optional<std::string> HostOf(const std::string& serverUrl);

    // Whether ipv4 is on the subnet of one of interfaces (loopback and
    // tunnels don't count; an unknown prefix is taken as /24).
    [[nodiscard]] static bool SameSubnet(const std::string& ipv4, const std::vector<NetworkInterface>& interfaces);

    [[nodiscard]] static bool Probe(const Offer& offer, const Fetch& fetch);

    // The real Fetch, over cpp-httplib.
    [[nodiscard]] static Fetch HttpFetch();
};

}  // namespace mango::remote
