#include "DlnaDiscovery.hpp"

#include <httplib.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <future>
#include <mutex>
#include <optional>
#include <set>

#include "dlna/DlnaUrl.hpp"
#include "dlna/SsdpMessage.hpp"
#include "dlna/SsdpSocket.hpp"
#include "dlna/control/DlnaDescription.hpp"
#include "log/Log.hpp"
#include "network/NetworkUtils.hpp"

namespace mango
{

namespace
{

using namespace std::chrono_literals;

constexpr std::string_view kSearchTarget = "urn:schemas-upnp-org:device:MediaRenderer:1";
// How long devices may wait before answering; below the listen time.
constexpr int kMxSeconds = 2;
// The search goes out twice: UDP multicast drops packets on busy Wi-Fi.
constexpr int kSearchCopies = 2;
constexpr auto kFetchTimeout = 3s;

// Some devices answer every search with all their services: keep only
// renderers.
bool IsRendererReply(const SsdpMessage& reply)
{
    const auto target = reply.Header("st");
    return reply.IsSearchReply() && !reply.Header("location").empty() &&
           (target.find("MediaRenderer") != std::string::npos || target.find("AVTransport") != std::string::npos);
}

std::optional<std::string> FetchText(const std::string& url)
{
    const auto parts = DlnaUrl::Split(url);
    if (!parts)
    {
        return std::nullopt;
    }

    httplib::Client client(parts->origin);
    client.set_connection_timeout(kFetchTimeout);
    client.set_read_timeout(kFetchTimeout);
    const auto response = client.Get(parts->path);
    if (!response || response->status != 200)
    {
        Log::Debug(LogCategory::Discovery, "DLNA: no description at {}", url);
        return std::nullopt;
    }
    return response->body;
}

std::optional<DlnaDevice> FetchDevice(const std::string& location, const std::string& fromIp)
{
    const auto xml = FetchText(location);
    if (!xml)
    {
        return std::nullopt;
    }
    auto device = DlnaDescription::ParseRenderer(*xml, location);
    if (!device)
    {
        Log::Debug(LogCategory::Discovery, "DLNA: {} is not a renderer", location);
        return std::nullopt;
    }
    device->ipAddress = fromIp;
    return device;
}

std::string DeviceKey(const DlnaDevice& device)
{
    return std::format("{} ({}, {} {}, {})", device.name, device.ipAddress, device.manufacturer, device.modelName,
        device.udn);
}

}  // namespace

DlnaDiscoveryResult DlnaDiscovery::Discover(int timeoutMs)
{
    Locations locations;
    if (!CollectLocations(timeoutMs, locations))
    {
        return {.devices = {}, .succeeded = false};
    }

    auto devices = FetchDevices(locations);
    LogChanges(devices);
    return {.devices = std::move(devices), .succeeded = true};
}

bool DlnaDiscovery::CollectLocations(int timeoutMs, Locations& locations)
{
    SsdpSocket socket;
    // Read per search, so discovery follows the machine onto a new network.
    if (!socket.OpenForSearch(NetworkUtils::GetLanIPAddress()))
    {
        return false;
    }

    const auto search = SsdpMessage::Search(kSearchTarget, kMxSeconds);
    bool sent = false;
    for (int i = 0; i < kSearchCopies; ++i)
    {
        sent = socket.SendToGroup(search) || sent;
    }
    if (!sent)
    {
        Log::Error(LogCategory::Discovery, "DLNA: failed to send the SSDP search");
        return false;
    }

    Log::Debug(LogCategory::Discovery, "searching for DLNA renderers");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (true)
    {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        const auto datagram = socket.Receive(left);
        if (!datagram)
        {
            break;
        }
        const auto reply = SsdpMessage::Parse(datagram->text);
        if (reply && IsRendererReply(*reply))
        {
            locations.emplace(reply->Header("location"), datagram->fromIp);
        }
    }
    return true;
}

std::vector<DlnaDevice> DlnaDiscovery::FetchDevices(const Locations& locations)
{
    std::vector<std::future<std::optional<DlnaDevice>>> fetches;
    for (const auto& [location, fromIp] : locations)
    {
        fetches.push_back(std::async(std::launch::async, FetchDevice, location, fromIp));
    }

    // A device that answered on several addresses or locations is listed once.
    std::vector<DlnaDevice> devices;
    std::set<std::string> udns;
    for (auto& fetch : fetches)
    {
        if (auto device = fetch.get(); device && udns.insert(device->udn).second)
        {
            devices.push_back(std::move(*device));
        }
    }
    std::ranges::sort(devices, {}, &DlnaDevice::name);
    return devices;
}

// Only what changed since the last discovery is logged at Info.
void DlnaDiscovery::LogChanges(const std::vector<DlnaDevice>& devices)
{
    static std::mutex mutex;
    static std::set<std::string> known;

    std::set<std::string> found;
    for (const auto& device : devices)
    {
        found.insert(DeviceKey(device));
    }

    std::lock_guard lock(mutex);
    for (const auto& key : found)
    {
        if (!known.contains(key))
        {
            Log::Info(LogCategory::Discovery, "found DLNA renderer {}", key);
        }
    }
    for (const auto& key : known)
    {
        if (!found.contains(key))
        {
            Log::Info(LogCategory::Discovery, "lost DLNA renderer {}", key);
        }
    }
    Log::Debug(LogCategory::Discovery, "{} DLNA renderer(s) found", found.size());
    known = std::move(found);
}

}  // namespace mango
