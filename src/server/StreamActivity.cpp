#include "StreamActivity.hpp"

std::atomic<std::chrono::steady_clock::rep> StreamActivity::s_lastRequestTicks{kNever};
std::mutex StreamActivity::s_ownersMutex;
std::map<std::string, std::chrono::steady_clock::time_point> StreamActivity::s_lastRequestByOwner;

void StreamActivity::NoteRequest(const StreamOwner& owner)
{
    const auto now = std::chrono::steady_clock::now();
    s_lastRequestTicks.store(now.time_since_epoch().count());

    std::lock_guard lock(s_ownersMutex);
    s_lastRequestByOwner.insert_or_assign(owner.key, now);
}

std::optional<std::chrono::steady_clock::time_point> StreamActivity::LastRequest(const StreamOwner& owner)
{
    std::lock_guard lock(s_ownersMutex);
    const auto found = s_lastRequestByOwner.find(owner.key);
    return found != s_lastRequestByOwner.end() ? std::optional(found->second) : std::nullopt;
}

std::optional<std::chrono::steady_clock::duration> StreamActivity::TimeSinceLastRequest()
{
    const auto ticks = s_lastRequestTicks.load();
    if (ticks == kNever)
    {
        return std::nullopt;
    }

    const std::chrono::steady_clock::time_point lastRequest{std::chrono::steady_clock::duration{ticks}};
    return std::chrono::steady_clock::now() - lastRequest;
}
