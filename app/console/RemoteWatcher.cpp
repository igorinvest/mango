#include "console/RemoteWatcher.hpp"

#include "console/ConsoleText.hpp"

namespace mango::cli
{

RemoteWatcher::RemoteWatcher(mango::RemoteStreaming& remote, Output& events) : m_remote(remote), m_events(events)
{
    m_remote.SetChangedHandler([this] { OnChanged(); });
}

RemoteWatcher::~RemoteWatcher() { m_remote.SetChangedHandler({}); }

mango::RemoteState RemoteWatcher::State() const
{
    return ParseJson<mango::RemoteState>(m_remote.GetStateJson()).value_or(mango::RemoteState{});
}

bool RemoteWatcher::WaitUntil(const std::function<bool()>& condition, std::chrono::milliseconds timeout)
{
    std::unique_lock lock(m_mutex);
    return m_changed.wait_for(lock, timeout, condition);
}

// On the remote thread: wakes waiting commands. Notices are printed from
// the session's list (see SessionWatcher).
void RemoteWatcher::OnChanged()
{
    {
        std::lock_guard lock(m_mutex);
    }
    m_changed.notify_all();
    PrintIncomingCode();
}

// `pair-nearby` prints its own code; one the other side started shows here.
void RemoteWatcher::PrintIncomingCode()
{
    const auto pairing = State().lanPairing;
    std::string code;
    {
        std::lock_guard lock(m_mutex);
        if (pairing.stage != "comparing" || pairing.startedHere || pairing.code == m_printedCode)
        {
            return;
        }
        m_printedCode = pairing.code;
        code = pairing.code;
    }
    m_events.Print("{} wants to pair: code {}. If {} shows the same code, type `confirm`; otherwise `cancel`.",
        pairing.peerName.empty() ? "A Mango nearby" : pairing.peerName, code,
        pairing.peerName.empty() ? "it" : pairing.peerName);
}

}  // namespace mango::cli
