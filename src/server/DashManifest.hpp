#pragma once

#include <cstdint>
#include <string>

namespace DashManifest
{

// manifest, with the movie's whole length added while ffmpeg still writes
// it as a live ("dynamic") one, which has none: the TV shows the real
// length from the start rather than a live stream's. The segment list
// still bounds what it can play. Unchanged once finished ("static", with
// its own length), when it already has one, or when seconds isn't known.
[[nodiscard]] std::string WithKnownDuration(std::string manifest, std::int64_t seconds);

}  // namespace DashManifest
