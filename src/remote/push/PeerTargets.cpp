#include "PeerTargets.hpp"

namespace mango::remote
{

void PeerTargets::Set(const std::string& peerId, const std::string& peerName, std::vector<RemoteReceiverTarget> targets)
{
    std::lock_guard lock(m_mutex);
    auto& peer = m_peers[peerId];
    peer.name = peerName;
    peer.targets = std::move(targets);
}

void PeerTargets::Rename(const std::string& peerId, const std::string& peerName)
{
    std::lock_guard lock(m_mutex);
    if (const auto peer = m_peers.find(peerId); peer != m_peers.end())
    {
        peer->second.name = peerName;
    }
}

void PeerTargets::Forget(const std::string& peerId)
{
    std::lock_guard lock(m_mutex);
    m_peers.erase(peerId);
}

void PeerTargets::SetStatus(const std::string& peerId, CastStatusMessage status)
{
    std::lock_guard lock(m_mutex);
    if (const auto found = m_peers.find(peerId); found != m_peers.end())
    {
        found->second.statuses[status.target] = std::move(status);
    }
}

std::vector<PeerTarget> PeerTargets::All() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PeerTarget> all;
    for (const auto& [peerId, peer] : m_peers)
    {
        for (const auto& target : peer.targets)
        {
            all.push_back({.peerId = peerId, .peerName = peer.name, .target = target});
        }
    }
    return all;
}

std::vector<RemoteReceiverTarget> PeerTargets::Of(const std::string& peerId) const
{
    std::lock_guard lock(m_mutex);
    const auto found = m_peers.find(peerId);
    return found != m_peers.end() ? found->second.targets : std::vector<RemoteReceiverTarget>{};
}

std::optional<CastStatusMessage> PeerTargets::Status(const std::string& peerId, const std::string& targetId) const
{
    std::lock_guard lock(m_mutex);
    const auto peer = m_peers.find(peerId);
    if (peer == m_peers.end())
    {
        return std::nullopt;
    }
    const auto status = peer->second.statuses.find(targetId);
    return status != peer->second.statuses.end() ? std::optional(status->second) : std::nullopt;
}

void PeerTargets::ClearStatus(const std::string& peerId, const std::string& targetId)
{
    std::lock_guard lock(m_mutex);
    if (const auto found = m_peers.find(peerId); found != m_peers.end())
    {
        found->second.statuses.erase(targetId);
    }
}

}  // namespace mango::remote
