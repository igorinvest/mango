#pragma once

#include <map>
#include <string>
#include <vector>

#include "dlna/control/DlnaDevice.hpp"

namespace mango
{

// Finds DLNA renderers on the local network: an SSDP search for
// MediaRenderer:1, then each reply's device description over HTTP.
class DlnaDiscovery
{
   public:
    // Blocks for about timeoutMs plus the description fetches (run in
    // parallel, a few seconds at most). Logs the renderers found and lost.
    [[nodiscard]] static DlnaDiscoveryResult Discover(int timeoutMs = 3000);

   private:
    // Description URL -> the IP that answered.
    using Locations = std::map<std::string, std::string>;

    [[nodiscard]] static bool CollectLocations(int timeoutMs, Locations& locations);
    [[nodiscard]] static std::vector<DlnaDevice> FetchDevices(const Locations& locations);
    static void LogChanges(const std::vector<DlnaDevice>& devices);
};

}  // namespace mango
