#pragma once

#include "ChromecastDiscovery.hpp"

namespace mango
{

// One pass over the local network for "_googlecast._tcp", timeoutMs long:
// every receiver that answered, named by its TXT "fn" when it has one.
// succeeded is false when the search couldn't start at all. Blocks for the
// whole timeout.
//
// Two backends: ChromecastBrowse_Apple.cpp uses the system's DNS-SD, as
// iOS and tvOS allow an mDNS socket of our own only with Apple's multicast
// entitlement; ChromecastBrowse_Mdns.cpp (Windows and Linux) sends its own
// query.
ChromecastDiscoveryResult BrowseChromecasts(int timeoutMs);

}  // namespace mango
