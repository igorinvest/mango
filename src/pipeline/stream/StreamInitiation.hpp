#pragma once

#include <string>

namespace mango
{

// Result of Engine::InitiateStream — relative paths (e.g.
// "<streamId>/index.mpd") under the server's /stream/. success is false when the file wasn't found
// in the library or nothing could be started; subtitleAddress is empty when none was requested/
// produced.
struct StreamInitiation
{
    bool success = false;

    // The stream's random ID (see StreamId): the first path segment of
    // every URL it's served under. A subtitle track's URL is
    // "/stream/<streamId>/<index>.vtt". It stops working once the stream is
    // stopped or replaced.
    std::string streamId;

    // "http://<ip>:<port>", the server's address on the current network,
    // where it listens for this stream. Prefix it to
    // "/stream/<streamAddress>"; don't reuse an address read earlier — the
    // network and the port can differ between streams.
    std::string serverUrl;
    std::string streamAddress;
    std::string subtitleAddress;

    // True when this started a fresh ffmpeg conversion; false when it
    // reused one already running or finished for the same file and audio
    // track (including one kept from before an app restart). Native apps
    // only wait GetStreamStartDelayMs before playing a fresh one.
    bool startedNewTranscode = false;

    // The tracks the stream plays — the chosen ones, and what the engine
    // picked for the rest (see TrackSelector). -1 for none (subtitles off).
    int audioTrackId = -1;
    int subtitleTrackId = -1;

    // Why no stream was started, when success is false: "noVideoEncoder",
    // "ffmpegMissing" (Linux: no ffmpeg found at startup),
    // "unsupportedCodec", "fileUnreadable", "outputFailed" or "unknown"
    // (see ConversionErrors::ToString). Empty on success.
    std::string error;

    // For a paired peer's video only: "direct" when serverUrl is the
    // peer's own address (the TV fetches from it on this network), "relay"
    // when it's this server's /remote/<peerId>; empty for local videos.
    std::string path;
};

}  // namespace mango
