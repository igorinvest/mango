#pragma once

#include "chromecast/CastDevice.hpp"
#include "pipeline/playback/PlaybackEnd.hpp"

namespace mango::CastPlaybackEnd
{

// A Chromecast status (its state, plus MEDIA_STATUS's idleReason) as the
// player-neutral PlayerEnd that PlaybackEndDetector judges. A status that
// didn't say which media plays (hasMediaInfo false, mid-seek) is Unknown,
// not OtherContent.
[[nodiscard]] PlayerEnd FromStatus(const CastPlaybackStatus& status);

}  // namespace mango::CastPlaybackEnd
