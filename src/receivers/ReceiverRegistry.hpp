#pragma once

#include <string>
#include <vector>

#include "ChromecastReceiver.hpp"
#include "DlnaReceiver.hpp"
#include "PeerReceiver.hpp"

namespace mango
{

// The receivers the session plays on, by kind. Scanned kinds (Chromecast,
// DLNA)
// are found together by Scan; a paired Mango's devices are its latest
// list, read without a scan (PeerDevices). A new kind is one more member
// here, added to m_scanned when it's found by a scan.
class ReceiverRegistry
{
   public:
    ReceiverRegistry(CastCommands& cast, RemoteStreaming& remote);

    ReceiverRegistry(const ReceiverRegistry&) = delete;
    ReceiverRegistry& operator=(const ReceiverRegistry&) = delete;

    // The receiver for kind, nullptr for an unknown one.
    [[nodiscard]] Receiver* For(const std::string& kind);

    // The devices of these scanned kinds, scanned in parallel. Blocking.
    // succeeded unless every scan failed (no kinds: nothing to fail).
    [[nodiscard]] ReceiverDiscovery Scan(const std::vector<std::string>& kinds);

    // Not blocking.
    [[nodiscard]] std::vector<ReceiverDevice> PeerDevices();

   private:
    ChromecastReceiver m_chromecast;
    DlnaReceiver m_dlna;
    PeerReceiver m_peer;
    std::vector<Receiver*> m_all;
    std::vector<Receiver*> m_scanned;
};

}  // namespace mango
