#pragma once

#include <optional>
#include <vector>

#include "Fingerprint.hpp"

// Finds the same audio in two fingerprints, wherever it is in each. Pure
// functions, no I/O.
namespace PieceMatcher
{

// Two values describe the same audio when they differ in at most this many
// of their 32 bits.
inline constexpr int kMaxBitDifference = 6;

// A short sound over the shared audio (an effect, a line of dialogue) breaks
// a stretch only when it's longer than this.
inline constexpr double kMaxGapSeconds = 2.0;

// Shared stretches shorter than this are logos, stings or bumpers.
inline constexpr double kMinPieceSeconds = 15.0;

// Longer than this, two files are the same episode (a duplicate or another
// cut), not two episodes sharing an intro.
inline constexpr double kMaxPieceSeconds = 180.0;

// Audio the same in a and b: [aStart, aEnd) in a's time, and where it is in
// b's: b's time = a's time + offset.
struct Stretch
{
    double aStart = 0.0;
    double aEnd = 0.0;
    double offset = 0.0;

    [[nodiscard]] double Length() const { return aEnd - aStart; }
};

struct PairMatch
{
    // Every stretch from kMinPieceSeconds to kMaxPieceSeconds long.
    std::vector<Stretch> stretches;

    // A stretch longer than kMaxPieceSeconds: the pair is ignored.
    bool sameEpisode = false;
};

[[nodiscard]] PairMatch Match(const Fingerprint& a, const Fingerprint& b);

// Where piece (a part of another episode's fingerprint) is in episode, in
// episode's time. std::nullopt when it isn't there, or is there more than
// once: then nobody can tell which one to skip.
[[nodiscard]] std::optional<SkipRange> Locate(const Fingerprint& piece, const Fingerprint& episode);

}  // namespace PieceMatcher
