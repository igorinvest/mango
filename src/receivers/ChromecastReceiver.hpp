#pragma once

#include "CastCommands.hpp"
#include "Receiver.hpp"

namespace mango
{

// Chromecasts: found over mDNS, controlled over CastV2 (see CastCommands). receiverId
// "<ip>:<port>", DASH, keyed in device-profiles.json by DeviceProfiles::ChromecastKey.
class ChromecastReceiver final : public Receiver
{
   public:
    explicit ChromecastReceiver(CastCommands& cast);

    [[nodiscard]] std::string_view Kind() const override;
    [[nodiscard]] ReceiverDiscovery Discover() override;
    [[nodiscard]] CastPlaybackStatus QueryStatus(const ReceiverDevice& device) override;
    CastCommandResult Play(const ReceiverDevice& device) override;
    CastCommandResult Pause(const ReceiverDevice& device) override;
    CastCommandResult Stop(const ReceiverDevice& device) override;
    CastCommandResult Seek(const ReceiverDevice& device, double positionSeconds) override;
    CastCommandResult SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) override;
    CastCommandResult Load(const ReceiverDevice& device, const ReceiverLoadRequest& request) override;

   private:
    [[nodiscard]] static ReceiverDevice ToDevice(const CastDevice& device);

    CastCommands& m_cast;
};

}  // namespace mango
