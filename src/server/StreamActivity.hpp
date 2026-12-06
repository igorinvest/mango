#pragma once

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <string>

#include "../pipeline/stream/target/StreamOwner.hpp"

// When the HTTP server last served a stream file (/stream/...) to any client.
// A player that's actually playing keeps fetching segments, whoever started
// it (native app, CLI, another device) — so this is the one signal that
// covers every way playback can happen. Native apps use it to keep the
// machine awake (see SleepPreventer on macOS/Windows).
class StreamActivity
{
public:
    // Called from the /stream route — any httplib worker thread — for a
    // file of owner's stream.
    static void NoteRequest(const StreamOwner& owner);

    // Any owner's. std::nullopt if nothing has been served since launch.
    static std::optional<std::chrono::steady_clock::duration> TimeSinceLastRequest();

    // owner's, for its streaming session (see StreamingSession).
    static std::optional<std::chrono::steady_clock::time_point> LastRequest(const StreamOwner& owner);

private:
    static constexpr auto kNever = std::chrono::steady_clock::rep{-1};

    static std::atomic<std::chrono::steady_clock::rep> s_lastRequestTicks;
    static std::mutex s_ownersMutex;
    static std::map<std::string, std::chrono::steady_clock::time_point> s_lastRequestByOwner;
};
