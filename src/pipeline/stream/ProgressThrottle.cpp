#include "ProgressThrottle.hpp"

bool ProgressThrottle::Offer(const ConversionProgressEvent& event, double readyPercent, Clock::time_point now)
{
    const auto found = m_entries.find(event.streamId);
    if (found == m_entries.end())
    {
        m_entries.emplace(event.streamId, Entry{.lastSent = now, .lastPercent = event.percent, .held = std::nullopt});
        return true;
    }

    auto& entry = found->second;
    const bool urgent = IsUrgent(event, entry, readyPercent);
    entry.lastPercent = event.percent;
    if (urgent || now - entry.lastSent >= kInterval)
    {
        entry.lastSent = now;
        entry.held.reset();
        return true;
    }
    entry.held = event;
    return false;
}

bool ProgressThrottle::IsUrgent(const ConversionProgressEvent& event, const Entry& entry, double readyPercent)
{
    const bool reachesReady = entry.lastPercent < readyPercent && event.percent >= readyPercent;
    return reachesReady || event.completed || event.failed || event.removed;
}

std::vector<ConversionProgressEvent> ProgressThrottle::TakeDue(Clock::time_point now)
{
    std::vector<ConversionProgressEvent> due;
    for (auto& [streamId, entry] : m_entries)
    {
        if (entry.held && now - entry.lastSent >= kInterval)
        {
            due.push_back(std::move(*entry.held));
            entry.held.reset();
            entry.lastSent = now;
        }
    }
    return due;
}

std::optional<ProgressThrottle::Clock::time_point> ProgressThrottle::NextDue() const
{
    std::optional<Clock::time_point> next;
    for (const auto& [streamId, entry] : m_entries)
    {
        if (entry.held && (!next || entry.lastSent + kInterval < *next))
        {
            next = entry.lastSent + kInterval;
        }
    }
    return next;
}

void ProgressThrottle::Forget(const std::string& streamId) { m_entries.erase(streamId); }
