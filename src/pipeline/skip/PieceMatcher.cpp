#include "PieceMatcher.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace PieceMatcher
{

namespace
{

using Values = std::vector<std::uint32_t>;

// Shifts with the most matching values are checked for stretches.
constexpr std::size_t kCandidateShifts = 5;
constexpr int kMinShiftVotes = 10;

// Values are indexed by their top 20 bits, so a few differing low bits
// still find the shift.
constexpr int kKeyShift = 12;

// A key found this often in one fingerprint is silence or a held tone: it
// would vote for every shift.
constexpr std::size_t kMaxKeyRepeats = 50;

// Runs at shifts this close are the same audio found twice.
constexpr int kNearShifts = 2;

// At least this share of a stretch's values differ from each other.
// Silence matches silence, but it isn't a piece.
constexpr double kMinDistinctShare = 0.5;

// Locate: the piece's edges were computed with audio around it that the
// other episode may not have, so they may not match.
constexpr double kEdgeSlackSeconds = 2.0;

// [start, end) in a, and b's index = a's index + shift.
struct Run
{
    int start = 0;
    int end = 0;
    int shift = 0;

    [[nodiscard]] int Length() const { return end - start; }
};

bool SameAudio(std::uint32_t x, std::uint32_t y) { return std::popcount(x ^ y) <= kMaxBitDifference; }

std::unordered_map<std::uint32_t, std::vector<int>> IndexByKey(const Values& values)
{
    std::unordered_map<std::uint32_t, std::vector<int>> index;
    for (int i = 0; i < static_cast<int>(values.size()); ++i)
    {
        index[values[i] >> kKeyShift].push_back(i);
    }
    return index;
}

std::vector<int> CandidateShifts(const Values& a, const Values& b)
{
    const auto index = IndexByKey(b);
    std::unordered_map<int, int> votes;
    for (int i = 0; i < static_cast<int>(a.size()); ++i)
    {
        const auto found = index.find(a[i] >> kKeyShift);
        if (found == index.end() || found->second.size() > kMaxKeyRepeats)
        {
            continue;
        }
        for (const int j : found->second)
        {
            ++votes[j - i];
        }
    }

    std::vector<std::pair<int, int>> ranked(votes.begin(), votes.end());
    std::ranges::sort(ranked, [](const auto& x, const auto& y) { return x.second > y.second; });
    std::vector<int> shifts;
    for (const auto& [shift, count] : ranked)
    {
        if (shifts.size() == kCandidateShifts || count < kMinShiftVotes)
        {
            break;
        }
        shifts.push_back(shift);
    }
    return shifts;
}

std::vector<Run> RunsAtShift(const Values& a, const Values& b, int shift, int maxGap)
{
    const int first = std::max(0, -shift);
    const int last = std::min(static_cast<int>(a.size()), static_cast<int>(b.size()) - shift);
    std::vector<Run> runs;
    int runStart = -1;
    int lastMatch = -1;
    for (int i = first; i < last; ++i)
    {
        if (!SameAudio(a[i], b[i + shift]))
        {
            continue;
        }
        if (runStart >= 0 && i - lastMatch - 1 > maxGap)
        {
            runs.push_back({runStart, lastMatch + 1, shift});
            runStart = -1;
        }
        if (runStart < 0)
        {
            runStart = i;
        }
        lastMatch = i;
    }
    if (runStart >= 0)
    {
        runs.push_back({runStart, lastMatch + 1, shift});
    }
    return runs;
}

bool Informative(const Values& a, const Run& run)
{
    const std::unordered_set<std::uint32_t> distinct(a.begin() + run.start, a.begin() + run.end);
    return static_cast<double>(distinct.size()) >= kMinDistinctShare * run.Length();
}

bool Overlap(const Run& x, const Run& y) { return x.start < y.end && y.start < x.end; }

bool Duplicate(const Run& run, const std::vector<Run>& kept)
{
    return std::ranges::any_of(kept, [&run](const Run& other) {
        return std::abs(run.shift - other.shift) <= kNearShifts && Overlap(run, other);
    });
}

// The informative runs of at least minItems values, longest first, each
// audio only once.
std::vector<Run> DistinctRuns(const Values& a, const Values& b, int minItems, int maxGap)
{
    std::vector<Run> runs;
    for (const int shift : CandidateShifts(a, b))
    {
        for (const auto& run : RunsAtShift(a, b, shift, maxGap))
        {
            if (run.Length() >= minItems && Informative(a, run))
            {
                runs.push_back(run);
            }
        }
    }
    std::ranges::sort(runs, [](const Run& x, const Run& y) { return x.Length() > y.Length(); });

    std::vector<Run> kept;
    for (const auto& run : runs)
    {
        if (!Duplicate(run, kept))
        {
            kept.push_back(run);
        }
    }
    return kept;
}

int Items(double seconds, double itemSeconds) { return static_cast<int>(std::ceil(seconds / itemSeconds)); }

double Offset(const Fingerprint& a, const Fingerprint& b, const Run& run)
{
    return b.TimeAt(run.start + run.shift) - a.TimeAt(run.start);
}

// Fingerprints from different tool versions can't be compared.
bool Comparable(const Fingerprint& a, const Fingerprint& b)
{
    return a.itemSeconds > 0.0 && std::abs(a.itemSeconds - b.itemSeconds) < 1e-6;
}

}  // namespace

PairMatch Match(const Fingerprint& a, const Fingerprint& b)
{
    PairMatch match;
    if (!Comparable(a, b))
    {
        return match;
    }

    const auto runs = DistinctRuns(a.values, b.values, Items(kMinPieceSeconds, a.itemSeconds),
        Items(kMaxGapSeconds, a.itemSeconds));
    for (const auto& run : runs)
    {
        if (run.Length() * a.itemSeconds > kMaxPieceSeconds)
        {
            return {.stretches = {}, .sameEpisode = true};
        }
        match.stretches.push_back(
            {.aStart = a.TimeAt(run.start), .aEnd = a.TimeAt(run.end), .offset = Offset(a, b, run)});
    }
    return match;
}

std::optional<SkipRange> Locate(const Fingerprint& piece, const Fingerprint& episode)
{
    if (!Comparable(piece, episode) || piece.values.empty())
    {
        return std::nullopt;
    }

    const int slack = Items(kEdgeSlackSeconds, piece.itemSeconds);
    const int minItems = std::max(1, static_cast<int>(piece.values.size()) - 2 * slack);
    const auto runs =
        DistinctRuns(piece.values, episode.values, minItems, Items(kMaxGapSeconds, piece.itemSeconds));
    if (runs.size() != 1)
    {
        return std::nullopt;
    }

    const double offset = Offset(piece, episode, runs.front());
    return SkipRange{.startSeconds = piece.startSeconds + offset, .endSeconds = piece.EndSeconds() + offset};
}

}  // namespace PieceMatcher
