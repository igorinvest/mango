#pragma once

#include <array>
#include <string_view>

// File names inside a stream folder that the HTTP routes and the
// hand-written HLS master playlist (see StreamManager) depend on. Part of
// the MediaBackend contract: every backend writes its outputs under these
// names. The DASH manifest and the HLS master playlist themselves are named
// by the StreamProfile (see FileRecord::getStreamEntry).
namespace StreamOutputLayout
{
// The backend-produced HLS video/audio media playlist. Wrapped by the
// master playlist, so never itself the public stream entry point.
inline constexpr const char* kHlsMediaPlaylistName = "stream.m3u8";

// The companion WebVTT playlist written next to kHlsMediaPlaylistName when
// a subtitle track is muxed into an HLS stream.
inline constexpr const char* kHlsSubtitlePlaylistName = "stream_vtt.m3u8";

// Progressive (DLNA): the backend writes an HLS media playlist under
// kHlsMediaPlaylistName with MPEG-TS segments named like this, and the
// server joins them into one response under kProgressiveStreamName (see
// dlna/server/ProgressiveStream.hpp), which is also the profile's entry name.
inline constexpr const char* kProgressiveSegmentPattern = "seg_%05d.ts";
inline constexpr const char* kProgressiveStreamName = "stream.ts";

// What a stream is made of: manifests and playlists, init and media
// segments, subtitles. Every backend writes its outputs with these
// extensions.
inline constexpr std::array<std::string_view, 6> kServedExtensions{".mpd", ".m3u8", ".mp4", ".m4s", ".ts", ".vtt"};

// Whether the stream route may serve fileName from a stream folder. The
// folder also holds what was written for Mango itself (the stream's log,
// ffmpeg's log and progress, skip intro's work files), which no client
// may read: the logs name source files and folders.
[[nodiscard]] inline bool IsServed(std::string_view fileName)
{
    for (const auto extension : kServedExtensions)
    {
        if (fileName.size() > extension.size() && fileName.ends_with(extension))
        {
            return true;
        }
    }
    return false;
}
}  // namespace StreamOutputLayout
