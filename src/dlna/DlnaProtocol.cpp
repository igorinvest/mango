#include "DlnaProtocol.hpp"

#include <algorithm>
#include <format>

#include "file/DecimalText.hpp"

namespace mango
{

namespace
{

// "754.3", "12:34.3" or "00:12:34.3" into seconds.
std::optional<double> ParseNpt(std::string_view time)
{
    double seconds = 0.0;
    int parts = 0;
    while (!time.empty())
    {
        const auto colon = time.find(':');
        const auto value = DecimalText::Parse(time.substr(0, colon));
        if (!value || ++parts > 3)
        {
            return std::nullopt;
        }
        seconds = seconds * 60.0 + *value;
        time = colon == std::string_view::npos ? std::string_view() : time.substr(colon + 1);
    }
    return parts > 0 ? std::optional(seconds) : std::nullopt;
}

}  // namespace

std::string DlnaProtocol::ProtocolInfo() { return std::format("http-get:*:{}:{}", kTsMimeType, kContentFeatures); }

std::optional<double> DlnaProtocol::ParseTimeSeekStart(std::string_view header)
{
    constexpr std::string_view prefix = "npt=";
    const auto at = header.find(prefix);
    if (at == std::string_view::npos)
    {
        return std::nullopt;
    }
    auto range = header.substr(at + prefix.size());
    return ParseNpt(range.substr(0, range.find('-')));
}

std::optional<double> DlnaProtocol::ParseClockTime(std::string_view time) { return ParseNpt(time); }

std::string DlnaProtocol::FormatClockTime(double seconds)
{
    const auto millis = static_cast<long long>(std::max(seconds, 0.0) * 1000.0 + 0.5);
    return std::format("{}:{:02}:{:02}.{:03}", millis / 3'600'000, millis / 60'000 % 60, millis / 1000 % 60,
        millis % 1000);
}

std::string DlnaProtocol::TimeSeekReply(double startSeconds, double durationSeconds)
{
    return std::format("npt={:.3f}-{:.3f}/{:.3f}", startSeconds, durationSeconds, durationSeconds);
}

}  // namespace mango
