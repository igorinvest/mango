#include "ChromecastDiscovery.hpp"

#include <format>
#include <mutex>
#include <set>

#include "../log/Log.hpp"
#include "ChromecastBrowse.hpp"

namespace mango
{

namespace
{

std::string DeviceKey(const ChromecastDevice& device)
{
    return std::format("{} ({}:{}{}{})", device.name, device.ipAddress, device.port, device.castId.empty() ? "" : ", id ",
        device.castId);
}

// Only what changed since the last discovery is logged at Info: a rescan
// that finds the same TVs adds one Debug line.
void LogDeviceChanges(const std::vector<ChromecastDevice>& devices)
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
            Log::Info(LogCategory::Discovery, "found {}", key);
        }
    }
    for (const auto& key : known)
    {
        if (!found.contains(key))
        {
            Log::Info(LogCategory::Discovery, "lost {}", key);
        }
    }

    Log::Debug(LogCategory::Discovery, "{} device(s) found", found.size());
    known = std::move(found);
}

}  // namespace

ChromecastDiscoveryResult ChromecastDiscovery::DiscoverAndPrint(int timeoutMs)
{
    Log::Debug(LogCategory::Discovery, "searching for Chromecast devices");

    auto result = BrowseChromecasts(timeoutMs);
    if (result.succeeded)
    {
        LogDeviceChanges(result.devices);
    }
    return result;
}

}  // namespace mango
