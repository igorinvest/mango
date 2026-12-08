#include "StreamingSession.hpp"

#include "../log/Log.hpp"
#include "StreamActivity.hpp"
#include "network/NetworkUtils.hpp"

namespace
{

// When ownerKey's stream was last fetched; any stream's for the empty key
// (the port left open by a released hold).
std::optional<SessionPolicy::TimePoint> LastRequest(const std::string& ownerKey, SessionPolicy::TimePoint now)
{
    if (!ownerKey.empty())
    {
        return StreamActivity::LastRequest(StreamOwner{ownerKey});
    }
    const auto sinceLast = StreamActivity::TimeSinceLastRequest();
    return sinceLast ? std::optional(now - *sinceLast) : std::nullopt;
}

}  // namespace

StreamingSession::~StreamingSession() { Disable(); }

void StreamingSession::Enable(bool listenOnlyWhileStreaming)
{
    std::lock_guard lock(m_mutex);
    if (m_enabled)
    {
        return;
    }

    m_enabled = true;
    m_listenOnlyWhileStreaming = listenOnlyWhileStreaming;
    m_watchdog = std::thread([this] { WatchUntilDisabled(); });

    if (!AlwaysListensLocked())
    {
        Log::Info(LogCategory::Server, "ready; listening starts with the first stream");
        return;
    }
    ListenLocked();
}

void StreamingSession::SetListenOnlyWhileStreaming(bool enabled)
{
    std::lock_guard lock(m_mutex);
    m_listenOnlyWhileStreaming = enabled;
    ApplyListenModeLocked();
}

void StreamingSession::SetHeldOpen(bool held)
{
    std::lock_guard lock(m_mutex);
    m_heldOpen = held;
    ApplyListenModeLocked();
}

void StreamingSession::ApplyListenModeLocked()
{
    if (!m_enabled)
    {
        return;
    }

    if (AlwaysListensLocked())
    {
        ListenLocked();
        return;
    }
    if (!m_open)
    {
        return;
    }
    // Closes like after every owner's playback ended - a stream still
    // fetched keeps it open.
    const auto now = SessionPolicy::Clock::now();
    m_policies[""].OnStreamStarted(now);
    for (auto& [key, policy] : m_policies)
    {
        policy.OnPlaybackEnded(now);
    }
}

std::optional<std::string> StreamingSession::ListenLocked()
{
    // Read every time: the machine may be on another network than at the
    // last listen.
    auto baseUrl = m_server.Listen(NetworkUtils::GetLanIPAddress());
    m_open = baseUrl.has_value();
    return baseUrl;
}

void StreamingSession::Disable()
{
    {
        std::lock_guard lock(m_mutex);
        if (!m_enabled)
        {
            return;
        }
        m_enabled = false;
        m_open = false;
    }

    m_wake.notify_all();
    m_watchdog.join();
    m_server.Close();
}

std::optional<std::string> StreamingSession::Open(const StreamOwner& owner)
{
    std::lock_guard lock(m_mutex);
    if (!m_enabled)
    {
        return std::nullopt;
    }

    auto baseUrl = ListenLocked();
    m_policies[owner.key].OnStreamStarted(SessionPolicy::Clock::now());
    return baseUrl;
}

void StreamingSession::NotePlaybackEnded(const StreamOwner& owner)
{
    std::lock_guard lock(m_mutex);
    if (const auto found = m_policies.find(owner.key); m_open && found != m_policies.end())
    {
        found->second.OnPlaybackEnded(SessionPolicy::Clock::now());
    }
}

void StreamingSession::NoteStillPlaying(const StreamOwner& owner)
{
    // Only an owner whose playback still holds the port: a status poll
    // after its session ended doesn't reopen it.
    std::lock_guard lock(m_mutex);
    if (const auto found = m_policies.find(owner.key); found != m_policies.end())
    {
        found->second.OnStillPlaying(SessionPolicy::Clock::now());
    }
}

mango::ServerStatus StreamingSession::GetStatus() const
{
    auto status = m_server.GetStatus();

    std::lock_guard lock(m_mutex);
    status.isRunning = m_enabled;
    return status;
}

void StreamingSession::WatchUntilDisabled()
{
    std::unique_lock lock(m_mutex);
    while (m_enabled)
    {
        m_wake.wait_for(lock, CheckInterval, [this] { return !m_enabled; });
        if (m_enabled)
        {
            CloseIfDue();
        }
    }
}

// Called with m_mutex held. Open() holds it too while it listens, so a
// close can't land between a stream start and its URLs being handed out.
void StreamingSession::CloseIfDue()
{
    // Always listening: only follow the LAN address (or retry a failed
    // bind) — Listen is a no-op while the address is unchanged.
    if (AlwaysListensLocked())
    {
        ListenLocked();
        return;
    }

    if (!m_open)
    {
        return;
    }

    // Each owner's playback ends on its own; the port closes once all have.
    const auto now = SessionPolicy::Clock::now();
    std::erase_if(m_policies, [&](auto& item) { return item.second.ShouldClose(now, LastRequest(item.first, now)); });
    if (!m_policies.empty())
    {
        return;
    }

    Log::Info(LogCategory::Server, "streaming session over, closing the port");
    m_server.Close();
    m_open = false;
}

void StreamingSession::SetRemoteHandler(
    std::string routePattern, ServerWrapper::RemoteHandler handler)
{
    m_server.SetRemoteHandler(std::move(routePattern), std::move(handler));
}

void StreamingSession::SetDlnaHandler(ServerWrapper::RemoteHandler handler)
{
    m_server.SetDlnaHandler(std::move(handler));
}

void StreamingSession::SetProgressiveHandler(ServerWrapper::ProgressiveHandler handler)
{
    m_server.SetProgressiveHandler(std::move(handler));
}
