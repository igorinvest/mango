#pragma once

#include <mutex>
#include <optional>
#include <set>
#include <string>

#include "PlaybackEnd.hpp"

// Decides whether playback of a file "finished" or "stopped", for the
// apps' Play-next-in-folder. Both apps ask the engine, so the end-window
// rule exists once. Holds only the "stopped by the user" mark; positions
// come from PlaybackHistory and durations from the Library.
class PlaybackEndDetector
{
   public:
    static PlaybackEndDetector& GetInstance()
    {
        static PlaybackEndDetector instance;
        return instance;
    }

    PlaybackEndDetector(const PlaybackEndDetector&) = delete;
    PlaybackEndDetector& operator=(const PlaybackEndDetector&) = delete;

    // How close to the end (from ffprobe's duration) the last position has
    // to be for an end to count as Finished: max(60 s, 3%).
    static constexpr double endWindowMinimumSeconds = 60.0;
    static constexpr double endWindowFraction = 0.03;

    // Classifies fastHash's playback, using its library duration and last
    // reported position.
    PlaybackEndKind Classify(const std::string& fastHash, const PlayerEnd& end) const;

    // The rule itself, with every input passed in — Classify's core, kept
    // free of Library/PlaybackHistory so it can be tested on its own.
    // durationSeconds <= 0 means unknown: the player's word is trusted then.
    static PlaybackEndKind Decide(const PlayerEnd& end, double durationSeconds,
        std::optional<double> lastReportedSeconds, bool stoppedByUser);

    static bool IsInEndWindow(double positionSeconds, double durationSeconds);

    // endReason "Ended"/"Stopped"/"Error" from a local player. A
    // Chromecast's status is turned into a PlayerEnd on its own side (see
    // CastPlaybackEnd).
    static PlayerEnd FromLocalEnd(const std::string& endReason, double positionSeconds);

    // The app's Stop button: whatever the player says next about fastHash
    // is Stopped, until BeginSession. Marks are per video: streams of
    // several owners play at once (see StreamOwner).
    void NotifyStoppedByUser(const std::string& fastHash);

    // A new stream of fastHash is starting — forgets its Stop mark.
    void BeginSession(const std::string& fastHash);


   private:
    PlaybackEndDetector() = default;

    bool IsStoppedByUser(const std::string& fastHash) const;

    // The verdict with its inputs: Info for the first non-Playing one,
    // Debug for every call.
    void LogVerdict(
        const std::string& fastHash, const PlayerEnd& end, PlaybackEndKind kind, const std::string& inputs) const;

    mutable std::mutex m_mutex;
    std::set<std::string> m_stoppedByUser;
    mutable std::optional<std::string> m_lastLoggedVerdict;
};
