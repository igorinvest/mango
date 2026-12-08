#pragma once

#include <string>

#include "dlna/DlnaDidl.hpp"
#include "dlna/control/DlnaDevice.hpp"

namespace mango
{

enum class DlnaCommandResult
{
    Success,
    // It answered, but refused (UPnP error), e.g. Pause with nothing loaded.
    Refused,
    Unreachable,
};

// What GetTransportInfo and GetPositionInfo say.
struct DlnaTransportStatus
{
    // "PLAYING", "PAUSED_PLAYBACK", "STOPPED", "TRANSITIONING",
    // "NO_MEDIA_PRESENT"; empty when unreachable.
    std::string state;
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    // The URI it plays; some TVs leave it empty.
    std::string trackUri;
};

// AVTransport actions on a DLNA renderer. Every call blocks for up to
// DlnaSoap::kTimeout.
class DlnaControl
{
   public:
    // SetAVTransportURI, then Play.
    static DlnaCommandResult Load(const DlnaDevice& device, const DlnaMedia& media);
    static DlnaCommandResult Play(const DlnaDevice& device);
    static DlnaCommandResult Pause(const DlnaDevice& device);
    static DlnaCommandResult Stop(const DlnaDevice& device);

    [[nodiscard]] static DlnaTransportStatus QueryStatus(const DlnaDevice& device);

   private:
    static DlnaCommandResult SetUri(const DlnaDevice& device, const DlnaMedia& media);
    // Play right after SetAVTransportURI: a TV still loading refuses it
    // for a moment.
    static DlnaCommandResult PlayWhenReady(const DlnaDevice& device);
};

}  // namespace mango
