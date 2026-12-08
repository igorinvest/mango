#include "SkipPlayback.hpp"

#include <algorithm>

namespace mango
{

void SkipPlayback::Start(const std::string& fastHash)
{
    m_fastHash = fastHash;
    m_introSkipped = false;
    m_creditsSkipped = false;
}

std::optional<double> SkipPlayback::Target(const LibraryEntry& entry, double positionSeconds, Converted converted)
{
    if (entry.fastHash != m_fastHash)
    {
        return std::nullopt;
    }
    if (auto target = SkipOnce(entry.intro, m_introSkipped, entry, positionSeconds, converted, false))
    {
        return target;
    }
    return SkipOnce(entry.credits, m_creditsSkipped, entry, positionSeconds, converted, true);
}

std::optional<double> SkipPlayback::SkipOnce(const std::optional<SkipRange>& range, bool& skipped,
    const LibraryEntry& entry, double positionSeconds, Converted converted, bool credits)
{
    if (!range || skipped)
    {
        return std::nullopt;
    }
    const auto target = TargetIn(*range, entry, positionSeconds, converted, credits);
    skipped = target.has_value();
    return target;
}

std::optional<double> SkipPlayback::TargetIn(
    const SkipRange& range, const LibraryEntry& entry, double positionSeconds, Converted converted, bool credits)
{
    if (positionSeconds < range.startSeconds || positionSeconds > range.endSeconds - kMinRemainingSeconds)
    {
        return std::nullopt;
    }
    const auto landing = Landing(range, entry, credits);
    if (landing <= positionSeconds || !Reachable(landing, entry, converted))
    {
        return std::nullopt;
    }
    return landing;
}

// The piece's end; for credits near the video's end, the end itself.
double SkipPlayback::Landing(const SkipRange& range, const LibraryEntry& entry, bool credits)
{
    const auto duration = entry.durationSeconds;
    const auto tail = std::max(kEndSeconds, duration * kEndFraction);
    if (credits && duration > 0.0 && range.endSeconds >= duration - tail)
    {
        return std::max(range.endSeconds, duration - kFinishLeadSeconds);
    }
    return range.endSeconds;
}

bool SkipPlayback::Reachable(double seconds, const LibraryEntry& entry, Converted converted)
{
    return converted.completed || converted.seconds >= std::min(seconds + kConvertedAheadSeconds, entry.durationSeconds);
}

}  // namespace mango
