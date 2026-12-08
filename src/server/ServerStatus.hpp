#pragma once

#include <string>

namespace mango
{

// Snapshot of the server's state. The HTTP port is open only while
// something streams (see StreamingSession): ip/port are the last streaming
// session's (empty/0 before the first), isRunning says Start() was called
// and streams can be started, isListening whether the port is open right
// now. Stream URLs come from StreamInitiation::serverUrl, not from here.
struct ServerStatus
{
    std::string ip;
    int port = 0;
    bool isRunning = false;
    bool isListening = false;

    bool operator==(const ServerStatus&) const = default;
};

}  // namespace mango
