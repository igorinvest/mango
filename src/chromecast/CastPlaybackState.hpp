#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <string_view>

namespace mango
{

// A receiver's playback state — a Chromecast's, or a DLNA TV's or peer's
// mapped onto the same states.
enum class CastPlaybackState
{
    Unreachable,  // couldn't connect, or no reply within the timeout
    Idle,         // connected; no non-idle app is running
    Active,       // a non-idle app is running, but it didn't answer a media status query
    Buffering,
    Playing,
    Paused,
};

namespace CastPlaybackStates
{

// The state names in JSON, indexed by the enum's value.
inline constexpr std::array<std::string_view, 6> kNames{
    "Unreachable", "Idle", "Active", "Buffering", "Playing", "Paused"};

constexpr std::string_view Name(CastPlaybackState state)
{
    return kNames[static_cast<std::size_t>(state)];
}

// A media session is loaded: playing, paused or buffering.
constexpr bool HasMedia(CastPlaybackState state)
{
    return state == CastPlaybackState::Playing || state == CastPlaybackState::Paused ||
           state == CastPlaybackState::Buffering;
}

}  // namespace CastPlaybackStates

// Why a media session went IDLE: MEDIA_STATUS's idleReason.
enum class IdleReason
{
    Finished,     // played to the end
    Cancelled,    // stopped by someone
    Interrupted,  // another LOAD replaced it
    Error,        // the player gave up
};

namespace IdleReasons
{

// The names a Chromecast sends, indexed by the enum's value.
inline constexpr std::array<std::string_view, 4> kNames{
    "FINISHED", "CANCELLED", "INTERRUPTED", "ERROR"};

constexpr std::string_view Name(IdleReason reason)
{
    return kNames[static_cast<std::size_t>(reason)];
}

// std::nullopt for a name not listed (none, or one newer than this code).
constexpr std::optional<IdleReason> Parse(std::string_view name)
{
    const auto it = std::ranges::find(kNames, name);
    return it == kNames.end() ? std::nullopt
                              : std::optional(static_cast<IdleReason>(it - kNames.begin()));
}

}  // namespace IdleReasons

}  // namespace mango

// Read and written by name ("Playing"), as the native apps see it. Declared
// without including glaze, so this public header doesn't need it.
namespace glz
{
template <class T>
struct meta;
}

template <>
struct glz::meta<mango::CastPlaybackState>
{
    using enum mango::CastPlaybackState;
    static constexpr auto keys = mango::CastPlaybackStates::kNames;
    static constexpr std::array value{Unreachable, Idle, Active, Buffering, Playing, Paused};
};

template <>
struct glz::meta<mango::IdleReason>
{
    using enum mango::IdleReason;
    static constexpr auto keys = mango::IdleReasons::kNames;
    static constexpr std::array value{Finished, Cancelled, Interrupted, Error};
};

// Logs show the state's name.
template <>
struct std::formatter<mango::CastPlaybackState> : std::formatter<std::string_view>
{
    auto format(mango::CastPlaybackState state, std::format_context& context) const
    {
        return std::formatter<std::string_view>::format(
            mango::CastPlaybackStates::Name(state), context);
    }
};

template <>
struct std::formatter<mango::IdleReason> : std::formatter<std::string_view>
{
    auto format(mango::IdleReason reason, std::format_context& context) const
    {
        return std::formatter<std::string_view>::format(mango::IdleReasons::Name(reason), context);
    }
};
