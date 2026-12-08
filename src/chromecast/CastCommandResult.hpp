#pragma once

#include <array>
#include <cstddef>
#include <format>
#include <string_view>

namespace mango
{

// What came of a command sent to a receiver — a Chromecast's, or a DLNA
// TV's or peer's mapped onto the same results.
enum class CastCommandResult
{
    Success,            // command sent and a fresh MEDIA_STATUS confirmed it took effect
    SentUnconfirmed,    // command sent, but no confirmation arrived within the timeout
    NoActiveMedia,      // nothing is currently loaded on the device to control
    Unreachable,        // couldn't connect to the device
    TrackNotAvailable,  // the subtitle track can't be switched to in place; nothing was sent
};

namespace CastCommandResults
{

// The names the apps get, indexed by the enum's value.
inline constexpr std::array<std::string_view, 5> kNames{
    "Success", "SentUnconfirmed", "NoActiveMedia", "Unreachable", "TrackNotAvailable"};

constexpr std::string_view Name(CastCommandResult result)
{
    return kNames[static_cast<std::size_t>(result)];
}

// The command went out: confirmed or not.
constexpr bool WasSent(CastCommandResult result)
{
    return result == CastCommandResult::Success ||
           result == CastCommandResult::SentUnconfirmed;
}

}  // namespace CastCommandResults

}  // namespace mango

// Logs show the result's name.
template <>
struct std::formatter<mango::CastCommandResult> : std::formatter<std::string_view>
{
    auto format(mango::CastCommandResult result, std::format_context& context) const
    {
        return std::formatter<std::string_view>::format(
            mango::CastCommandResults::Name(result), context);
    }
};
