#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Fingerprint.hpp"

// The intro or the end credits of a folder's episodes: the piece of audio
// that most of them share, and where it is in each. Pure functions, no I/O.
namespace FolderPieces
{

// A piece must be in at least this share of the episodes with that
// window's fingerprint, and in at least 2.
inline constexpr double kMinEpisodeShare = 2.0 / 3.0;

// While fewer episodes than this are known, a piece must be at least
// kFewEpisodesMinSeconds long: chance matches (reused background music) are
// likeliest then.
inline constexpr std::size_t kFewEpisodes = 4;
inline constexpr double kFewEpisodesMinSeconds = 30.0;

// Each range is rounded inward by this much at both ends, so a skip never
// cuts into the story.
inline constexpr double kInwardSeconds = 0.5;

struct Episode
{
    std::string id;
    Fingerprint fingerprint;
};

struct Result
{
    // The episodes the piece was found in exactly once, by id. The others
    // skip nothing.
    std::map<std::string, SkipRange> ranges;
};

// Several pieces qualifying: the earliest is the intro, the latest the
// credits.
[[nodiscard]] Result Find(SkipKind kind, const std::vector<Episode>& episodes);

// max(2, ⌈2N/3⌉).
[[nodiscard]] std::size_t RequiredEpisodes(std::size_t episodeCount);

}  // namespace FolderPieces
