#pragma once

#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "target/StreamOwner.hpp"

// A change in how far a stream's conversion has got, as StreamManager
// announces it (see StreamManager::AddProgressListener).
struct ConversionProgressEvent
{
    std::string streamId;
    StreamOwner owner;
    std::string fastHash;
    // Of the source's duration, 0-100; 100 once completed.
    double percent = 0.0;
    bool completed = false;
    bool failed = false;
    // The stream was stopped and is gone: its owner has no stream now.
    bool removed = false;
    // The file is an episode of a library folder (see SkipAnalyzer).
    bool inFolder = false;
};

// Decides when each stream's progress changes go out: at most once a second
// per stream. These go out at once: a stream's first change, the percent
// reaching readyPercent (the stream may start playing), completed, failed
// and removed. A change held back goes out when its second is up (TakeDue),
// unless a newer one replaces it first. Not thread-safe: StreamManager
// holds a lock around it.
class ProgressThrottle
{
   public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto kInterval = std::chrono::seconds(1);

    // event's change at now: true when it goes out now; otherwise it's held.
    [[nodiscard]] bool Offer(const ConversionProgressEvent& event, double readyPercent, Clock::time_point now);

    // The held changes whose second is up at now; they count as sent.
    [[nodiscard]] std::vector<ConversionProgressEvent> TakeDue(Clock::time_point now);

    // When the next held change is due; std::nullopt when none is held.
    [[nodiscard]] std::optional<Clock::time_point> NextDue() const;

    // Forgets streamId: its next change counts as its first.
    void Forget(const std::string& streamId);

   private:
    struct Entry
    {
        Clock::time_point lastSent;
        double lastPercent = 0.0;
        std::optional<ConversionProgressEvent> held;
    };

    [[nodiscard]] static bool IsUrgent(
        const ConversionProgressEvent& event, const Entry& entry, double readyPercent);

    std::map<std::string, Entry> m_entries;
};
