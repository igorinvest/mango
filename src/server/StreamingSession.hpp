#pragma once

#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "../pipeline/stream/target/StreamOwner.hpp"
#include "ServerWrapper.hpp"
#include "SessionPolicy.hpp"
#include "server/ServerStatus.hpp"

// By default the HTTP port is open only while something streams: a stream
// start opens it on the current LAN address, and it closes when playback
// ends, after a long idle, or when the engine stops (see SessionPolicy for
// the rule). So nothing listens on a network the user isn't casting on.
// Each stream owner (see StreamOwner) has its own SessionPolicy: the port
// closes once every owner's playback has ended.
// With "listen only while streaming" off (see ListenModeSetting) it stays
// open while enabled, and follows the LAN address when it changes.
class StreamingSession
{
public:
    ~StreamingSession();

    // Engine::Start: streams can be started from now on. Starts the
    // watchdog; listens right away only when listenOnlyWhileStreaming is
    // off.
    void Enable(bool listenOnlyWhileStreaming);

    // Engine::Stop: closes the listener and stops the watchdog.
    void Disable();

    // owner's stream is about to be handed out: listens on the current LAN
    // address (see NetworkUtils::GetLanIPAddress) and returns the
    // "http://<ip>:<port>" its URLs start with. std::nullopt when disabled
    // or the address can't be bound.
    std::optional<std::string> Open(const StreamOwner& owner);

    // The setting changed. Turned off: listens now. Turned on: the session
    // closes like after a playback end — once nothing is fetched for a
    // while, so a TV playing right now isn't cut off.
    void SetListenOnlyWhileStreaming(bool enabled);

    // While held, the port stays open like with listenOnlyWhileStreaming
    // off: the DLNA media server needs it reachable for TVs that browse.
    // Released: back to the setting, closing like after a playback end.
    void SetHeldOpen(bool held);

    // A player said owner's playback from this server ended.
    void NotePlaybackEnded(const StreamOwner& owner);

    // A TV status poll shows owner's stream from this server still playing,
    // paused or buffering.
    void NoteStillPlaying(const StreamOwner& owner);

    mango::ServerStatus GetStatus() const;

    // See ServerWrapper::SetRemoteHandler. Before Enable.
    void SetRemoteHandler(std::string routePattern, ServerWrapper::RemoteHandler handler);

    // See ServerWrapper::SetDlnaHandler. Before Enable.
    void SetDlnaHandler(ServerWrapper::RemoteHandler handler);

    // See ServerWrapper::SetProgressiveHandler. Before Enable.
    void SetProgressiveHandler(ServerWrapper::ProgressiveHandler handler);

   private:
    // How often the watchdog checks SessionPolicy::ShouldClose.
    static constexpr auto CheckInterval = std::chrono::seconds(5);

    void WatchUntilDisabled();
    void CloseIfDue();

    // Listens on the current LAN address. Called with m_mutex held.
    std::optional<std::string> ListenLocked();

    // Whether the port stays open while enabled. Called with m_mutex held.
    [[nodiscard]] bool AlwaysListensLocked() const { return !m_listenOnlyWhileStreaming || m_heldOpen; }

    // After the setting or the hold changed. Called with m_mutex held.
    void ApplyListenModeLocked();

    ServerWrapper m_server;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    // By owner key, while its playback may still need the port. Empty key:
    // the port left open by a released hold.
    std::map<std::string, SessionPolicy> m_policies;
    bool m_enabled = false;
    bool m_open = false;
    bool m_listenOnlyWhileStreaming = true;
    bool m_heldOpen = false;
    std::thread m_watchdog;
};
