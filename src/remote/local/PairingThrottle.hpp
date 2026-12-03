#pragma once

#include <chrono>
#include <deque>

namespace mango::remote
{

// After 3 cancelled or failed pairings on the network within 5 minutes,
// new requests are refused for 5 minutes, so nobody can keep popping up
// pairing sheets or try codes one after another.
class PairingThrottle
{
   public:
    using Clock = std::chrono::steady_clock;

    static constexpr int kMaxFailures = 3;
    static constexpr std::chrono::minutes kWindow{5};
    static constexpr std::chrono::minutes kPause{5};

    void NoteFailure(Clock::time_point now)
    {
        m_failures.push_back(now);
        Forget(now);
        if (static_cast<int>(m_failures.size()) >= kMaxFailures)
        {
            m_pausedUntil = now + kPause;
            m_failures.clear();
        }
    }

    [[nodiscard]] bool IsPaused(Clock::time_point now) const { return now < m_pausedUntil; }

   private:
    void Forget(Clock::time_point now)
    {
        while (!m_failures.empty() && now - m_failures.front() > kWindow)
        {
            m_failures.pop_front();
        }
    }

    std::deque<Clock::time_point> m_failures;
    Clock::time_point m_pausedUntil{};
};

}  // namespace mango::remote
