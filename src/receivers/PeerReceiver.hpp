#pragma once

#include <optional>
#include <string>

#include "Receiver.hpp"

namespace mango
{

class RemoteStreaming;

namespace remote
{
class RemoteCore;
}

// A's side of pushing: a
// paired Mango's devices ("peer:<peerId>:<targetId>", kind "peer"), asked
// to play over the link, with their status and commands going the same
// way.
class PeerReceiver final : public Receiver
{
   public:
    explicit PeerReceiver(RemoteStreaming& remote);

    [[nodiscard]] std::string_view Kind() const override;

    // Not blocking: the peers' latest lists.
    [[nodiscard]] ReceiverDiscovery Discover() override;

    // The peer's last castStatus, as a TV's status: "Idle" without media
    // until the first.
    [[nodiscard]] CastPlaybackStatus QueryStatus(const ReceiverDevice& device) override;

    // Success, or Unreachable when the peer's link is down.
    CastCommandResult Play(const ReceiverDevice& device) override;
    CastCommandResult Pause(const ReceiverDevice& device) override;
    CastCommandResult Stop(const ReceiverDevice& device) override;
    CastCommandResult Seek(const ReceiverDevice& device, double positionSeconds) override;
    CastCommandResult SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) override;

    std::string AskToPlay(const ReceiverDevice& device, const std::string& fastHash, double startSeconds,
        const TrackRequest& tracks) override;

    // The paired Mango a device of this kind belongs to; std::nullopt for
    // any other device.
    [[nodiscard]] static std::optional<std::string> PeerIdOf(const std::string& receiverId);

   private:
    struct TargetId
    {
        std::string peerId;
        std::string targetId;
    };

    [[nodiscard]] static std::optional<TargetId> Parse(const std::string& receiverId);
    [[nodiscard]] remote::RemoteCore& Remote();
    [[nodiscard]] bool IsUp(const std::string& peerId);
    CastCommandResult Control(const ReceiverDevice& device, const std::string& action, double seconds = 0.0);

    RemoteStreaming& m_remote;
};

}  // namespace mango
