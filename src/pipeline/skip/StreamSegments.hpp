#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The audio segments a conversion has written to its stream folder, with
// their times, so a window of the episode can be decoded from them instead
// of from the source file (see FingerprintJob). File names are relative to
// the stream folder.
struct StreamSegment
{
    std::string file;
    double startSeconds = 0.0;
    double durationSeconds = 0.0;

    [[nodiscard]] double EndSeconds() const { return startSeconds + durationSeconds; }
};

struct StreamSegments
{
    // fMP4's init segment; empty for MPEG-TS.
    std::string initFile;
    std::vector<StreamSegment> segments;

    [[nodiscard]] double EndSeconds() const { return segments.empty() ? 0.0 : segments.back().EndSeconds(); }
};

namespace StreamSegmentReader
{

// An HLS media playlist written by ffmpeg (stream.m3u8: fMP4 for AirPlay,
// MPEG-TS for DLNA). Audio and video share its segments.
[[nodiscard]] std::optional<StreamSegments> ReadHls(std::string_view playlist);

// A DASH manifest written by ffmpeg: its audio representation's own files.
[[nodiscard]] std::optional<StreamSegments> ReadDash(std::string_view manifest);

// The segments overlapping [fromSeconds, toSeconds).
[[nodiscard]] StreamSegments Window(const StreamSegments& all, double fromSeconds, double toSeconds);

// A finished HLS playlist of these segments, for ffmpeg to decode. Written
// into the stream folder, so the relative names resolve.
[[nodiscard]] std::string WindowPlaylist(const StreamSegments& window);

}  // namespace StreamSegmentReader
