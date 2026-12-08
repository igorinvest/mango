#pragma once

#include <chrono>
#include <functional>
#include <mutex>
#include <string>

#include "session/SessionState.hpp"
#include "threading/SessionThread.hpp"

namespace mango
{

// Each part's latest state. Written on the session thread, read from any.
class SessionSnapshots
{
   public:
    // Returns whether value differs from what its part held; the first
    // store of each part always counts as a change.
    template <typename T>
    bool Store(T value)
    {
        std::lock_guard lock(m_mutex);
        auto& stored = std::get<T>(m_parts);
        if (m_stored.Has(kSessionPartOf<T>) && stored == value)
        {
            return false;
        }
        stored = std::move(value);
        m_stored |= kSessionPartOf<T>;
        return true;
    }

    template <typename T>
    [[nodiscard]] T Get() const
    {
        std::lock_guard lock(m_mutex);
        return std::get<T>(m_parts);
    }

   private:
    mutable std::mutex m_mutex;
    SessionPartTypes m_parts;
    SessionParts m_stored;
};

// Coalesces changes: Mark() only notes the parts, and the handler gets every
// part marked since its last call, at most once per interval.
class ChangeNotifier
{
   public:
    ChangeNotifier(SessionThread& thread, std::chrono::milliseconds interval);

    void SetHandler(SessionChangedHandler handler);

    // Any thread.
    void Mark(SessionParts parts);

   private:
    void Flush();

    SessionThread& m_thread;
    const std::chrono::milliseconds m_interval;

    std::mutex m_mutex;
    SessionChangedHandler m_handler;
    SessionParts m_dirty;
    bool m_flushScheduled = false;
    SessionThread::Clock::time_point m_lastFlush{};
};

}  // namespace mango
