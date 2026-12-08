#pragma once

#include <optional>
#include <string>

#include "pipeline/library/LibraryEntry.hpp"
#include "pipeline/skip/SkipRange.hpp"

namespace mango
{

// "Skip intros and end credits": where the playing video should jump to,
// judged on each position its player reports. Each piece is skipped once
// per playback, so seeking back into it plays it.
class SkipPlayback
{
   public:
    // How far the playing video's conversion has got.
    struct Converted
    {
        double seconds = 0.0;
        bool completed = false;
    };

    // Within this of a piece's end, it's let play out.
    static constexpr double kMinRemainingSeconds = 2.0;
    // A jump waits until the conversion is this far past where it lands.
    static constexpr double kConvertedAheadSeconds = 10.0;
    // Credits ending this close to the end (or within kEndFraction of the
    // duration, whichever is more) end the video: nothing after them is
    // worth watching.
    static constexpr double kEndSeconds = 60.0;
    static constexpr double kEndFraction = 0.03;
    // Finishing jumps this far before the end, so the player ends the video
    // itself.
    static constexpr double kFinishLeadSeconds = 1.0;

    // A new playback of fastHash: nothing skipped yet.
    void Start(const std::string& fastHash);

    // Where to seek from positionSeconds, or std::nullopt. A piece whose
    // jump is returned counts as skipped.
    [[nodiscard]] std::optional<double> Target(const LibraryEntry& entry, double positionSeconds, Converted converted);

   private:
    [[nodiscard]] static std::optional<double> SkipOnce(const std::optional<SkipRange>& range, bool& skipped,
        const LibraryEntry& entry, double positionSeconds, Converted converted, bool credits);
    [[nodiscard]] static std::optional<double> TargetIn(
        const SkipRange& range, const LibraryEntry& entry, double positionSeconds, Converted converted, bool credits);
    [[nodiscard]] static double Landing(const SkipRange& range, const LibraryEntry& entry, bool credits);
    [[nodiscard]] static bool Reachable(double seconds, const LibraryEntry& entry, Converted converted);

    std::string m_fastHash;
    bool m_introSkipped = false;
    bool m_creditsSkipped = false;
};

}  // namespace mango
