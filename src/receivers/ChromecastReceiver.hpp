#pragma once

#include "Receiver.hpp"

namespace mango
{

// Chromecasts: found over mDNS, controlled over CastV2 (Engine's
// *CastDevice calls). receiverId "<ip>:<port>", DASH, keyed in
// device-profiles.json by DeviceProfiles::ChromecastKey.
class ChromecastReceiver final : public Receiver
{
   public:
    explicit ChromecastReceiver(Engine& engine);

    [[nodiscard]] std::string_view Kind() const override;
    [[nodiscard]] ReceiverDiscovery Discover() override;
    [[nodiscard]] CastPlaybackStatus QueryStatus(const ReceiverDevice& device) override;
    std::string Play(const ReceiverDevice& device) override;
    std::string Pause(const ReceiverDevice& device) override;
    std::string Stop(const ReceiverDevice& device) override;
    std::string Seek(const ReceiverDevice& device, double positionSeconds) override;
    std::string SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) override;
    std::string Load(const ReceiverDevice& device, const ReceiverLoadRequest& request) override;

   private:
    [[nodiscard]] static ReceiverDevice ToDevice(const CastDevice& device);

    Engine& m_engine;
};

}  // namespace mango
