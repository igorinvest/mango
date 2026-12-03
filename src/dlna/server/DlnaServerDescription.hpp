#pragma once

#include <string>
#include <string_view>

#include "DlnaServerIdentity.hpp"

namespace mango
{

// The XML a TV reads before browsing: the device description and the
// service descriptions (SCPD) of ContentDirectory and ConnectionManager.
// All URLs are host-relative, under /dlna/.
class DlnaServerDescription
{
   public:
    static constexpr std::string_view kDevicePath = "/dlna/description.xml";
    static constexpr std::string_view kContentDirectoryPath = "/dlna/ContentDirectory.xml";
    static constexpr std::string_view kConnectionManagerPath = "/dlna/ConnectionManager.xml";
    static constexpr std::string_view kContentDirectoryControl = "/dlna/control/ContentDirectory";
    static constexpr std::string_view kConnectionManagerControl = "/dlna/control/ConnectionManager";

    static constexpr std::string_view kDeviceType = "urn:schemas-upnp-org:device:MediaServer:1";
    static constexpr std::string_view kContentDirectoryType = "urn:schemas-upnp-org:service:ContentDirectory:1";
    static constexpr std::string_view kConnectionManagerType = "urn:schemas-upnp-org:service:ConnectionManager:1";

    [[nodiscard]] static std::string Device(const DlnaServerIdentity& identity);
    [[nodiscard]] static std::string ContentDirectory();
    [[nodiscard]] static std::string ConnectionManager();
};

}  // namespace mango
