#pragma once

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "PushMessages.hpp"

namespace mango::remote
{

// One device of a client that A can push to, for A's device list.
struct PeerTarget
{
    std::string peerId;
    std::string peerName;
    RemoteReceiverTarget target;
};

// A's side: each client's targets while its link is up, and the latest
// castStatus of each, for the session's peer devices. Safe from any thread.
class PeerTargets
{
   public:
    void Set(const std::string& peerId, const std::string& peerName, std::vector<RemoteReceiverTarget> targets);
    void Forget(const std::string& peerId);
    // Only a peer whose targets are known.
    void Rename(const std::string& peerId, const std::string& peerName);
    void SetStatus(const std::string& peerId, CastStatusMessage status);

    [[nodiscard]] std::vector<PeerTarget> All() const;
    [[nodiscard]] std::vector<RemoteReceiverTarget> Of(const std::string& peerId) const;
    [[nodiscard]] std::optional<CastStatusMessage> Status(const std::string& peerId, const std::string& targetId) const;

    // A request is about to go: the target's last status is stale.
    void ClearStatus(const std::string& peerId, const std::string& targetId);

   private:
    struct Peer
    {
        std::string name;
        std::vector<RemoteReceiverTarget> targets;
        std::map<std::string, CastStatusMessage> statuses;
    };

    mutable std::mutex m_mutex;
    std::map<std::string, Peer> m_peers;
};

}  // namespace mango::remote
