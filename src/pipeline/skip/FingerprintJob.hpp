#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "../stream/profiles/PlaylistType.hpp"
#include "Fingerprint.hpp"

// Where a conversion wrote its segments: the stream folder, its playlist
// type and the manifest listing them (stream.m3u8, or the DASH manifest).
struct StreamFolderSource
{
    std::filesystem::path folder;
    PlaylistType playlist = PlaylistType::DASH;
    std::string manifestName;
};

// One window of an episode fingerprinted from its stream folder, not from
// the source file: the segments are on the local disk and were just
// written. Synchronous; the decoding runs at the lowest priority.
namespace FingerprintJob
{

// std::nullopt when the segments don't cover the window yet, the folder
// went away, or decoding failed.
[[nodiscard]] std::optional<Fingerprint> Run(const StreamFolderSource& source, const SkipRange& window);

}  // namespace FingerprintJob
