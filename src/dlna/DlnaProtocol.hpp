#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mango
{

// What a DLNA TV expects around the MPEG-TS stream: the HTTP headers on the
// stream route and, later, the protocolInfo in DIDL-Lite (control and
// browse). Samsung and LG refuse a stream without these headers.
class DlnaProtocol
{
   public:
    // The type DLNA TVs know MPEG-TS by.
    static constexpr std::string_view kTsMimeType = "video/mpeg";

    // contentFeatures.dlna.org: time seek, no byte seek (OP=10), converted
    // (CI=1), streaming transfer mode, DLNA 1.5.
    static constexpr std::string_view kContentFeatures =
        "DLNA.ORG_OP=10;DLNA.ORG_CI=1;DLNA.ORG_FLAGS=01700000000000000000000000000000";

    // The res protocolInfo: "http-get:*:video/mpeg:<content features>".
    [[nodiscard]] static std::string ProtocolInfo();

    // The start of a TimeSeekRange.dlna.org header, in seconds:
    // "npt=754.3-", "npt=00:12:34.300-", "npt=12:34-". nullopt when it
    // can't be read.
    [[nodiscard]] static std::optional<double> ParseTimeSeekStart(std::string_view header);

    // UPnP's clock times ("1:02:03", "0:00:12.500", also plain seconds), as
    // in GetPositionInfo. nullopt for "NOT_IMPLEMENTED" and the like.
    [[nodiscard]] static std::optional<double> ParseClockTime(std::string_view time);

    // "H:MM:SS.mmm", as DIDL-Lite's res duration.
    [[nodiscard]] static std::string FormatClockTime(double seconds);

    // The reply's TimeSeekRange.dlna.org: "npt=754.300-5400.000/5400.000".
    [[nodiscard]] static std::string TimeSeekReply(double startSeconds, double durationSeconds);
};

}  // namespace mango
