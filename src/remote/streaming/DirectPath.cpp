#include "DirectPath.hpp"

#include <charconv>
#include <cstdint>
#include <regex>

#include <httplib.h>

namespace mango::remote
{

namespace
{

constexpr int kAssumedPrefix = 24;

// A small text file: anything longer isn't the probe.
constexpr std::size_t kMaxProbeBody = 256;

// "a.b.c.d" as a host-order number.
std::optional<std::uint32_t> ToNumber(std::string_view ipv4)
{
    std::uint32_t number = 0;
    for (int part = 0; part < 4; ++part)
    {
        unsigned value = 0;
        const auto [end, error] = std::from_chars(ipv4.data(), ipv4.data() + ipv4.size(), value);
        const auto used = static_cast<std::size_t>(end - ipv4.data());
        if (error != std::errc() || used == 0 || used > 3 || value > 255)
        {
            return std::nullopt;
        }
        number = (number << 8) | value;
        ipv4.remove_prefix(used);
        if (part < 3)
        {
            if (ipv4.empty() || ipv4.front() != '.')
            {
                return std::nullopt;
            }
            ipv4.remove_prefix(1);
        }
    }
    return ipv4.empty() ? std::optional(number) : std::nullopt;
}

std::uint32_t Mask(int prefixLength)
{
    return prefixLength <= 0 ? 0 : (prefixLength >= 32 ? 0xFFFFFFFFu : ~((1u << (32 - prefixLength)) - 1));
}

bool Counts(const NetworkInterface& candidate)
{
    return candidate.kind != NetworkInterfaceKind::Loopback && candidate.kind != NetworkInterfaceKind::Tunnel;
}

bool OnSubnet(std::uint32_t address, const NetworkInterface& candidate)
{
    const auto own = ToNumber(candidate.ipv4);
    const auto mask = Mask(candidate.prefixLength > 0 ? candidate.prefixLength : kAssumedPrefix);
    return own && (*own & mask) == (address & mask);
}

std::string Trimmed(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
    {
        text.pop_back();
    }
    return text;
}

}  // namespace

DirectPath::Choice DirectPath::Choose(const Offer& offer, const Inputs& inputs, const Fetch& fetch)
{
    if (!inputs.enabled)
    {
        return {false, "remoteDirectPlayback is off"};
    }
    if (offer.directUrl.empty() || offer.probe.empty())
    {
        return {false, "no direct address offered"};
    }
    if (inputs.failedBefore)
    {
        return {false, "the TV couldn't play from the peer earlier"};
    }
    const auto host = HostOf(offer.directUrl);
    if (!host)
    {
        return {false, "direct address isn't http://<IPv4>:<port>"};
    }
    if (!inputs.seenNearby && !SameSubnet(*host, inputs.interfaces))
    {
        return {false, "peer's address " + *host + " isn't on this network"};
    }
    if (!Probe(offer, fetch))
    {
        return {false, "probe at " + offer.directUrl + " failed"};
    }
    return {true, inputs.seenNearby ? "peer seen nearby, probe matched" : "same subnet, probe matched"};
}

std::optional<std::string> DirectPath::HostOf(const std::string& serverUrl)
{
    static const std::regex pattern(R"(^http://(\d{1,3}(?:\.\d{1,3}){3}):\d{1,5}$)");
    std::smatch match;
    if (!std::regex_match(serverUrl, match, pattern) || !ToNumber(match[1].str()))
    {
        return std::nullopt;
    }
    return match[1].str();
}

bool DirectPath::SameSubnet(const std::string& ipv4, const std::vector<NetworkInterface>& interfaces)
{
    const auto address = ToNumber(ipv4);
    if (!address)
    {
        return false;
    }
    for (const auto& candidate : interfaces)
    {
        if (Counts(candidate) && OnSubnet(*address, candidate))
        {
            return true;
        }
    }
    return false;
}

bool DirectPath::Probe(const Offer& offer, const Fetch& fetch)
{
    const auto path = "/stream/" + offer.streamId + "/" + kProbeFile;
    const auto body = fetch ? fetch(offer.directUrl, path, kProbeTimeout) : std::nullopt;
    return body && body->size() <= kMaxProbeBody && Trimmed(*body) == offer.probe;
}

DirectPath::Fetch DirectPath::HttpFetch()
{
    return [](const std::string& serverUrl, const std::string& path,
               std::chrono::milliseconds timeout) -> std::optional<std::string> {
        httplib::Client client(serverUrl);
        client.set_connection_timeout(timeout);
        client.set_read_timeout(timeout);
        client.set_write_timeout(timeout);
        client.set_keep_alive(false);
        const auto response = client.Get(path);
        if (!response || response->status != 200)
        {
            return std::nullopt;
        }
        return response->body;
    };
}

}  // namespace mango::remote
