#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// One segment of an HLS media playlist, with where it starts in the video.
struct HlsSegment
{
    std::string fileName;
    double startSeconds = 0.0;
    double durationSeconds = 0.0;
};

// The segments ffmpeg's HLS muxer has finished, read from its media
// playlist. A segment is listed only once it's complete, and
// #EXT-X-ENDLIST appears when the conversion is done.
struct HlsSegmentList
{
    std::vector<HlsSegment> segments;
    bool ended = false;

    // The segment that contains seconds; nullopt when it isn't converted
    // yet (or is past the end).
    [[nodiscard]] std::optional<std::size_t> SegmentAt(double seconds) const;

    // Skips segment names that aren't plain file names.
    [[nodiscard]] static HlsSegmentList Parse(std::string_view playlist);
};
