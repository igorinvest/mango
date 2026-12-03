#pragma once

#include <string>
#include <string_view>

#include "Engine.hpp"
#include "ReceiverDevice.hpp"
#include "pipeline/TrackRequest.hpp"

namespace mango
{

// One kind of device the session plays on: finding them, and everything
// sent to one. Every call blocks (network I/O or a peer's link) and runs
// off the session thread. Command results as Engine returns them:
// "Success", "SentUnconfirmed", "NoActiveMedia", "Unreachable",
// "TrackNotAvailable".
class Receiver
{
   public:
    virtual ~Receiver() = default;

    // ReceiverDevice::kind of its devices.
    [[nodiscard]] virtual std::string_view Kind() const = 0;

    [[nodiscard]] virtual ReceiverDiscovery Discover() = 0;

    // In a Chromecast's terms, which the end detection reads.
    [[nodiscard]] virtual CastPlaybackStatus QueryStatus(const ReceiverDevice& device) = 0;

    virtual std::string Play(const ReceiverDevice& device) = 0;
    virtual std::string Pause(const ReceiverDevice& device) = 0;
    virtual std::string Stop(const ReceiverDevice& device) = 0;
    virtual std::string Seek(const ReceiverDevice& device, double positionSeconds) = 0;
    virtual std::string SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) = 0;

    // ReceiverStart::LoadUrl: plays this server's stream. A receiver whose
    // devices are asked instead never gets it.
    virtual std::string Load(const ReceiverDevice& device, const ReceiverLoadRequest& request);

    // ReceiverStart::AskPeer: "" once it plays, else the error ("busy",
    // "notAllowed", "targetGone", "unavailable", a stream error). A
    // receiver whose devices load a URL never gets it.
    virtual std::string AskToPlay(
        const ReceiverDevice& device, const std::string& fastHash, double startSeconds, const TrackRequest& tracks);
};

}  // namespace mango
