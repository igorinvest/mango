#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

#include "console/Output.hpp"
#include "remote/RemoteStreaming.hpp"

namespace mango::cli
{

// The console's side of remote streaming's change handler: lets a command
// wait for a state (the invite's link, a ping's answer), and prints to
// events the code of a pairing another Mango on the network started with
// this one. Its notices are printed with the session's (see
// SessionWatcher).
class RemoteWatcher
{
   public:
    RemoteWatcher(mango::RemoteStreaming& remote, Output& events);
    ~RemoteWatcher();

    RemoteWatcher(const RemoteWatcher&) = delete;
    RemoteWatcher& operator=(const RemoteWatcher&) = delete;

    [[nodiscard]] mango::RemoteStreaming& Remote() { return m_remote; }
    [[nodiscard]] mango::RemoteState State() const;

    // Waits until condition holds, re-checking at every change. Returns
    // whether it did before timeout.
    bool WaitUntil(const std::function<bool()>& condition, std::chrono::milliseconds timeout);

   private:
    void OnChanged();
    void PrintIncomingCode();

    mango::RemoteStreaming& m_remote;
    Output& m_events;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::string m_printedCode;
};

}  // namespace mango::cli
