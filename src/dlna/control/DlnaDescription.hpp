#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "dlna/control/DlnaDevice.hpp"

namespace mango
{

// Reads a UPnP device description (the XML at an SSDP reply's LOCATION).
class DlnaDescription
{
   public:
    // The MediaRenderer in xml: the root device or one in its deviceList
    // (AV receivers often nest it). nullopt when xml doesn't parse or has
    // no device with an AVTransport service. ipAddress is left empty.
    [[nodiscard]] static std::optional<DlnaDevice> ParseRenderer(std::string_view xml, const std::string& location);
};

}  // namespace mango
