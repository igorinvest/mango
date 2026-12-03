#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "Engine.hpp"

namespace mango
{

// Watches a TV that was loaded with a paired peer's stream straight from
// the peer (StreamInitiation::path "direct"): B reaching the peer doesn't
// prove the TV can, since guest networks and isolating mesh nodes may block
// it. A load error, or no progress within the stall timeout, means the
// session reloads through B's relay (see
// docs/scope/direct-lan-playback-scope.md, section 3). Session thread only.
class DirectFallbackWatch
{
   public:
    using Clock = std::chrono::steady_clock;

    enum class Verdict
    {
        // Nothing decided yet, or not watching.
        Watching,
        // The TV plays: watching ends.
        Playing,
        // Reload through the relay: watching ends.
        FallBack,
    };

    explicit DirectFallbackWatch(std::chrono::milliseconds stallTimeout) : m_stallTimeout(stallTimeout) {}

    // The TV accepted the LOAD of fastHash from startSeconds at now.
    void Arm(const std::string& fastHash, double startSeconds, Clock::time_point now);
    void Disarm() { m_fastHash.clear(); }
    [[nodiscard]] bool IsArmed() const { return !m_fastHash.empty(); }
    [[nodiscard]] const std::string& FastHash() const { return m_fastHash; }

    // One status poll of the TV.
    [[nodiscard]] Verdict OnStatus(const CastPlaybackStatus& status, Clock::time_point now);

    // Where a reload through the relay should start: the last position the
    // TV reported for this stream, else the load's start.
    [[nodiscard]] double ResumeSeconds() const { return m_lastPosition.value_or(m_startSeconds); }

   private:
    [[nodiscard]] bool Progressed(const CastPlaybackStatus& status);

    const std::chrono::milliseconds m_stallTimeout;
    std::string m_fastHash;
    double m_startSeconds = 0.0;
    Clock::time_point m_deadline{};
    std::optional<double> m_firstPosition;
    std::optional<double> m_lastPosition;
};

}  // namespace mango
