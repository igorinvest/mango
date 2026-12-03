#pragma once

#include <optional>
#include <string_view>

// The kind of stream a player takes: DASH for Chromecast, HLS for
// AirPlay/AVPlayer, Progressive (one continuous MPEG-TS stream joined from
// .ts HLS segments) for DLNA TVs. Part of the Engine API, so a new protocol
// is a new value here rather than another flag.
enum class PlaylistType
{
    DASH,
    HLS,
    Progressive
};

namespace PlaylistTypes
{

// "dash", "hls", "progressive": the key in stream-profiles.json and the
// name in remote streaming's messages.
[[nodiscard]] std::string_view Key(PlaylistType playlist);
[[nodiscard]] std::optional<PlaylistType> FromKey(std::string_view key);

// "DASH", "HLS", "Progressive": for logs.
[[nodiscard]] std::string_view Name(PlaylistType playlist);

// The ffmpeg muxer that writes it. Progressive uses the HLS muxer with
// .ts segments, so it shares HLS's encoder checks.
[[nodiscard]] const char* Muxer(PlaylistType playlist);

}  // namespace PlaylistTypes
