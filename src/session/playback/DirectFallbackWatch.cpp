#include "DirectFallbackWatch.hpp"

namespace mango
{

namespace
{

// More than a receiver's rounding of a position that stands still.
constexpr double kMinProgressSeconds = 0.5;

bool IsLoadError(const CastPlaybackStatus& status)
{
    return status.state == CastPlaybackState::Idle && status.idleReason == IdleReason::Error;
}

}  // namespace

void DirectFallbackWatch::Arm(const std::string& fastHash, double startSeconds, Clock::time_point now)
{
    m_fastHash = fastHash;
    m_startSeconds = startSeconds;
    m_deadline = now + m_stallTimeout;
    m_firstPosition.reset();
    m_lastPosition.reset();
}

DirectFallbackWatch::Verdict DirectFallbackWatch::OnStatus(const CastPlaybackStatus& status, Clock::time_point now)
{
    if (!IsArmed())
    {
        return Verdict::Watching;
    }
    // A failed LOAD leaves no media behind: its fastHash is gone.
    if (IsLoadError(status))
    {
        Disarm();
        return Verdict::FallBack;
    }
    if (status.fastHash == m_fastHash && Progressed(status))
    {
        Disarm();
        return Verdict::Playing;
    }
    if (now >= m_deadline)
    {
        Disarm();
        return Verdict::FallBack;
    }
    return Verdict::Watching;
}

// Only Playing or Buffering count: a TV paused on the first frame hasn't
// shown it can fetch the segments after it.
bool DirectFallbackWatch::Progressed(const CastPlaybackStatus& status)
{
    if (status.state != CastPlaybackState::Playing && status.state != CastPlaybackState::Buffering)
    {
        return false;
    }
    m_lastPosition = status.currentTimeSeconds;
    if (!m_firstPosition)
    {
        m_firstPosition = status.currentTimeSeconds;
        return false;
    }
    return status.currentTimeSeconds - *m_firstPosition >= kMinProgressSeconds;
}

}  // namespace mango
