#pragma once

#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <string_view>

// What a player said about the media it was playing — player-neutral, so
// Chromecast (see CastPlaybackEnd) and a local AVPlayer go through the same
// end-of-playback rule.
enum class PlayerEndReason
{
    StillPlaying,  // playing, paused or buffering this server's stream
    Ended,         // the player reached the end of the media (IDLE/FINISHED, AVPlayer's end)
    Cancelled,     // stopped by someone (IDLE/CANCELLED, a Stop on the TV remote)
    Interrupted,   // another LOAD replaced it (IDLE/INTERRUPTED)
    Error,         // the player gave up (IDLE/ERROR)
    SessionGone,   // the media session disappeared without saying why
    OtherContent,  // the receiver now plays something this server didn't send
    Unknown,       // nothing useful: unreachable, or a state not listed above
};

struct PlayerEnd
{
    PlayerEndReason reason = PlayerEndReason::Unknown;

    // Where the player says it is, when it says so. The rule also uses the
    // last position the app reported (PlaybackHistory) — a receiver whose
    // session is gone reports none.
    std::optional<double> positionSeconds;
};

enum class PlaybackEndKind
{
    Playing,
    Finished,  // watched to the end — the app may start the next video
    Stopped,   // ended any other way — never start the next video
    Unknown,
};

namespace PlaybackEndKinds
{

// The names the apps get, indexed by the enum's value.
inline constexpr std::array<std::string_view, 4> kNames{
    "Playing", "Finished", "Stopped", "Unknown"};

constexpr std::string_view Name(PlaybackEndKind kind)
{
    return kNames[static_cast<std::size_t>(kind)];
}

// Finished or Stopped: the playback is over.
constexpr bool IsEnd(PlaybackEndKind kind)
{
    return kind == PlaybackEndKind::Finished || kind == PlaybackEndKind::Stopped;
}

}  // namespace PlaybackEndKinds

// Logs show the kind's name.
template <>
struct std::formatter<PlaybackEndKind> : std::formatter<std::string_view>
{
    auto format(PlaybackEndKind kind, std::format_context& context) const
    {
        return std::formatter<std::string_view>::format(PlaybackEndKinds::Name(kind), context);
    }
};
