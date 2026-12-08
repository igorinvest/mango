#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace mango::remote
{

// A pushed playback's state, as B tells A in castStatus. Idle once B's user
// took it over: the push ends there.
enum class PushState
{
    Idle,
    Loading,
    Playing,
    Paused,
    Buffering,
    Ended,
    Error,
};

namespace PushStates
{

// The names on the wire, indexed by the enum's value.
inline constexpr std::array<std::string_view, 7> kNames{
    "idle", "loading", "playing", "paused", "buffering", "ended", "error"};

constexpr std::string_view Name(PushState state) { return kNames[static_cast<std::size_t>(state)]; }

}  // namespace PushStates

}  // namespace mango::remote
