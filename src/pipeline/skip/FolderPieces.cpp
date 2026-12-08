#include "FolderPieces.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "PieceMatcher.hpp"

namespace FolderPieces
{

namespace
{

using Matches = std::vector<std::vector<PieceMatcher::PairMatch>>;

// Within one piece, a version at least this share as long as the longest
// is preferred when more episodes contain it: an episode isn't left out
// for a second or two of a shortened intro.
constexpr double kNearlyAsLong = 0.9;

// A piece as seen from one reference episode: [start, end) in its time,
// and the other episodes containing it, with their offsets.
struct Candidate
{
    std::size_t reference = 0;
    double start = 0.0;
    double end = 0.0;
    std::vector<std::pair<std::size_t, double>> containing;
    double medianStart = 0.0;
    double medianEnd = 0.0;

    [[nodiscard]] std::size_t Count() const { return containing.size() + 1; }
    [[nodiscard]] double Length() const { return end - start; }
};

Matches MatchAll(const std::vector<Episode>& episodes)
{
    Matches matches(episodes.size(), std::vector<PieceMatcher::PairMatch>(episodes.size()));
    for (std::size_t r = 0; r < episodes.size(); ++r)
    {
        for (std::size_t e = 0; e < episodes.size(); ++e)
        {
            if (r != e)
            {
                matches[r][e] = PieceMatcher::Match(episodes[r].fingerprint, episodes[e].fingerprint);
            }
        }
    }
    return matches;
}

// The offset of the one stretch containing [start, end); none when no
// stretch or several do.
std::optional<double> ContainingOffset(const PieceMatcher::PairMatch& match, double start, double end)
{
    std::optional<double> offset;
    for (const auto& stretch : match.stretches)
    {
        if (stretch.aStart <= start && stretch.aEnd >= end)
        {
            if (offset)
            {
                return std::nullopt;
            }
            offset = stretch.offset;
        }
    }
    return offset;
}

double Median(std::vector<double> values)
{
    std::ranges::sort(values);
    return values[values.size() / 2];
}

void SetMedians(Candidate& candidate)
{
    std::vector<double> starts{candidate.start};
    for (const auto& [episode, offset] : candidate.containing)
    {
        starts.push_back(candidate.start + offset);
    }
    candidate.medianStart = Median(starts);
    candidate.medianEnd = candidate.medianStart + candidate.Length();
}

std::optional<Candidate> CandidateAt(
    const Matches& matches, std::size_t reference, double start, double end, std::size_t required)
{
    Candidate candidate{.reference = reference, .start = start, .end = end, .containing = {}};
    for (std::size_t e = 0; e < matches.size(); ++e)
    {
        if (e == reference)
        {
            continue;
        }
        if (const auto offset = ContainingOffset(matches[reference][e], start, end))
        {
            candidate.containing.emplace_back(e, *offset);
        }
    }
    if (candidate.Count() < required)
    {
        return std::nullopt;
    }
    SetMedians(candidate);
    return candidate;
}

std::vector<Candidate> CandidatesFor(
    const Matches& matches, std::size_t reference, std::size_t required, double minLength)
{
    std::vector<double> starts;
    std::vector<double> ends;
    for (const auto& match : matches[reference])
    {
        for (const auto& stretch : match.stretches)
        {
            starts.push_back(stretch.aStart);
            ends.push_back(stretch.aEnd);
        }
    }

    std::vector<Candidate> candidates;
    for (const double start : starts)
    {
        for (const double end : ends)
        {
            if (end - start < minLength)
            {
                continue;
            }
            if (auto candidate = CandidateAt(matches, reference, start, end, required))
            {
                candidates.push_back(std::move(*candidate));
            }
        }
    }
    return candidates;
}

// Earlier for the intro, later for the credits; then the longer.
bool PlacedFirst(SkipKind kind, const Candidate& a, const Candidate& b)
{
    const double aPlace = kind == SkipKind::Intro ? a.medianStart : -a.medianEnd;
    const double bPlace = kind == SkipKind::Intro ? b.medianStart : -b.medianEnd;
    if (aPlace != bPlace)
    {
        return aPlace < bPlace;
    }
    return a.Length() > b.Length();
}

bool SamePiece(const Candidate& a, const Candidate& b)
{
    return a.medianStart < b.medianEnd && b.medianStart < a.medianEnd;
}

// Of the versions of one piece: nearly the longest, then in the most
// episodes, then the longest.
const Candidate& Best(const std::vector<const Candidate*>& versions)
{
    double longest = 0.0;
    for (const auto* version : versions)
    {
        longest = std::max(longest, version->Length());
    }
    const Candidate* best = nullptr;
    for (const auto* version : versions)
    {
        if (version->Length() < kNearlyAsLong * longest)
        {
            continue;
        }
        if (!best || version->Count() > best->Count() ||
            (version->Count() == best->Count() && version->Length() > best->Length()))
        {
            best = version;
        }
    }
    return *best;
}

std::optional<Candidate> Choose(SkipKind kind, const std::vector<Candidate>& candidates)
{
    if (candidates.empty())
    {
        return std::nullopt;
    }
    const auto& first = *std::ranges::min_element(
        candidates, [kind](const Candidate& a, const Candidate& b) { return PlacedFirst(kind, a, b); });

    std::vector<const Candidate*> versions;
    for (const auto& candidate : candidates)
    {
        if (SamePiece(candidate, first))
        {
            versions.push_back(&candidate);
        }
    }
    return Best(versions);
}

// The reference's values inside [start, end).
Fingerprint PieceOf(const Fingerprint& reference, double start, double end)
{
    const auto count = static_cast<long>(reference.values.size());
    const long first = std::clamp(
        static_cast<long>(std::ceil((start - reference.startSeconds) / reference.itemSeconds - 1e-9)), 0L, count);
    const long last = std::clamp(
        static_cast<long>(std::floor((end - reference.startSeconds) / reference.itemSeconds + 1e-9)), first, count);
    return Fingerprint{.startSeconds = reference.TimeAt(static_cast<double>(first)),
        .itemSeconds = reference.itemSeconds,
        .values = {reference.values.begin() + first, reference.values.begin() + last}};
}

std::optional<SkipRange> Inward(const SkipRange& range)
{
    const SkipRange inward{
        .startSeconds = range.startSeconds + kInwardSeconds, .endSeconds = range.endSeconds - kInwardSeconds};
    if (inward.Length() <= 0.0)
    {
        return std::nullopt;
    }
    return inward;
}

Result LocateEverywhere(const Fingerprint& piece, const std::vector<Episode>& episodes, std::size_t required)
{
    Result result;
    for (const auto& episode : episodes)
    {
        const auto range = PieceMatcher::Locate(piece, episode.fingerprint);
        if (const auto inward = range ? Inward(*range) : std::nullopt)
        {
            result.ranges[episode.id] = *inward;
        }
    }
    if (result.ranges.size() < required)
    {
        return {};
    }
    return result;
}

}  // namespace

std::size_t RequiredEpisodes(std::size_t episodeCount)
{
    const auto share = static_cast<std::size_t>(std::ceil(kMinEpisodeShare * static_cast<double>(episodeCount)));
    return std::max<std::size_t>(2, share);
}

Result Find(SkipKind kind, const std::vector<Episode>& episodes)
{
    if (episodes.size() < 2)
    {
        return {};
    }
    const auto required = RequiredEpisodes(episodes.size());
    const double minLength =
        episodes.size() < kFewEpisodes ? kFewEpisodesMinSeconds : PieceMatcher::kMinPieceSeconds;

    const auto matches = MatchAll(episodes);
    std::vector<Candidate> candidates;
    for (std::size_t reference = 0; reference < episodes.size(); ++reference)
    {
        auto found = CandidatesFor(matches, reference, required, minLength);
        std::ranges::move(found, std::back_inserter(candidates));
    }

    const auto chosen = Choose(kind, candidates);
    if (!chosen)
    {
        return {};
    }
    const auto piece = PieceOf(episodes[chosen->reference].fingerprint, chosen->start, chosen->end);
    return LocateEverywhere(piece, episodes, required);
}

}  // namespace FolderPieces
