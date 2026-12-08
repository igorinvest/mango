#pragma once

#include <filesystem>
#include <optional>

#include "Fingerprint.hpp"

// The audio fingerprint of what playlist plays: the media backend decodes
// its audio to PCM, and mango-fingerprint (next to the executable)
// fingerprints that, both at the lowest priority. Times count from the
// decoded audio's start. Temporary files go in workFolder. std::nullopt
// when there's no ffmpeg or no fingerprint tool, or either failed.
namespace FingerprintTool
{

[[nodiscard]] std::optional<Fingerprint> Run(
    const std::filesystem::path& playlist, const std::filesystem::path& workFolder);

}  // namespace FingerprintTool
