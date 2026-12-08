#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "SkipRange.hpp"

// The audio fingerprint of one window of an episode (see SkipKinds::Window): what
// mango-fingerprint computes from the window's decoded audio. values[i]
// describes the audio around startSeconds + i * itemSeconds in the episode.
struct Fingerprint
{
    double startSeconds = 0.0;
    double itemSeconds = 0.0;
    std::vector<std::uint32_t> values;

    [[nodiscard]] double TimeAt(double item) const { return startSeconds + item * itemSeconds; }
    [[nodiscard]] double EndSeconds() const { return TimeAt(static_cast<double>(values.size())); }
};

// The two windows an episode is fingerprinted in. They never overlap, so a
// piece can't be both (see SkipKinds::Window).
enum class SkipKind
{
    Intro,
    Credits
};

namespace SkipKinds
{

// Each window is at most this long, and at most half the episode.
inline constexpr double kWindowSeconds = 20.0 * 60.0;

// "intro", "credits": for file names and logs.
[[nodiscard]] std::string_view Name(SkipKind kind);

// The part of an episode of durationSeconds fingerprinted for kind: the
// start for the intro, the end for the credits.
[[nodiscard]] SkipRange Window(SkipKind kind, double durationSeconds);

}  // namespace SkipKinds

namespace FingerprintFiles
{

// mango-fingerprint's output ("MFP2": sample rate, item duration and delay
// in samples, count, values), for audio starting at startSeconds. Each
// value is placed at the middle of the audio it describes: half Chromaprint's
// delay after its item's start. std::nullopt when it isn't tool output.
[[nodiscard]] std::optional<Fingerprint> ReadToolOutput(const std::filesystem::path& file, double startSeconds);

// A stored fingerprint: the window's start, the item duration and the
// values. Written in place; a file cut off by a crash reads as none.
[[nodiscard]] bool Write(const std::filesystem::path& file, const Fingerprint& fingerprint);
[[nodiscard]] std::optional<Fingerprint> Read(const std::filesystem::path& file);

}  // namespace FingerprintFiles
