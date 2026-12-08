#include "ReceiverRegistry.hpp"

#include <algorithm>
#include <future>

#include "log/Log.hpp"

namespace mango
{

ReceiverRegistry::ReceiverRegistry(CastCommands& cast, RemoteStreaming& remote)
    : m_chromecast(cast),
      m_peer(remote),
      m_all{&m_chromecast, &m_dlna, &m_peer},
      m_scanned{&m_chromecast, &m_dlna}
{
}

Receiver* ReceiverRegistry::For(const std::string& kind)
{
    const auto it = std::ranges::find_if(m_all, [&kind](const Receiver* receiver) { return receiver->Kind() == kind; });
    if (it == m_all.end())
    {
        Log::Warning(LogCategory::UI, "no receiver for device kind '{}'", kind);
        return nullptr;
    }
    return *it;
}

ReceiverDiscovery ReceiverRegistry::Scan(const std::vector<std::string>& kinds)
{
    std::vector<Receiver*> wanted;
    std::ranges::copy_if(m_scanned, std::back_inserter(wanted),
        [&kinds](const Receiver* receiver) { return std::ranges::contains(kinds, receiver->Kind()); });

    ReceiverDiscovery all;
    all.succeeded = wanted.empty();
    // In parallel: each kind listens for a few seconds.
    std::vector<std::future<ReceiverDiscovery>> scans;
    for (auto* receiver : wanted)
    {
        scans.push_back(std::async(std::launch::async, [receiver] { return receiver->Discover(); }));
    }
    for (auto& scan : scans)
    {
        auto found = scan.get();
        all.succeeded = all.succeeded || found.succeeded;
        std::ranges::move(found.devices, std::back_inserter(all.devices));
    }
    return all;
}

std::vector<ReceiverDevice> ReceiverRegistry::PeerDevices() { return m_peer.Discover().devices; }

}  // namespace mango
