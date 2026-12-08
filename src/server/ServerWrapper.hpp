#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "httplib.h"
#include "pipeline/stream/StreamManager.hpp"
#include "pipeline/stream/profiles/PlaylistType.hpp"
#include "server/ServerStatus.hpp"

// The media server renderers (Chromecast, AirPlay, DLNA) fetch streams and
// covers from. GET-only, no control routes: the apps drive the engine
// in-process, and remote control goes through the paired peer channel.
// /remote/<peerId>/... forwards to a paired peer's server (see
// remote/forwarding/RemoteLinkHandler.hpp). The one exception is /dlna/,
// whose UPnP control is POSTed by TVs (see SetDlnaHandler).
// A Progressive stream's stream.ts goes to the progressive handler (see
// SetProgressiveHandler).
class ServerWrapper
{
public:
    using RemoteHandler = std::function<void(const httplib::Request &, httplib::Response &)>;
    using ProgressiveHandler = std::function<void(const httplib::Request&, httplib::Response&,
        const FoundStream&, const std::string& streamId)>;

    ~ServerWrapper();

    // Handles GET requests matching routePattern (a regex; /remote/<peerId>/...,
    // see remote/forwarding/RemoteLinkHandler.hpp); set before the first
    // Listen. Without one, nothing is routed there.
    void SetRemoteHandler(std::string routePattern, RemoteHandler handler);

    // Listens on ip, at the first free port from the configured one up, on
    // a fresh httplib::Server and its own thread. Already listening on ip:
    // nothing changes. On another address: closes that listener first.
    // Returns "http://<ip>:<port>", or std::nullopt when it can't bind.
    std::optional<std::string> Listen(const std::string &ip);

    // Handles GET and POST under /dlna/ (the DLNA media server, see
    // dlna/server/DlnaMediaServer.hpp); set before the first Listen.
    // Without one, those routes answer 404.
    void SetDlnaHandler(RemoteHandler handler);

    // Serves /stream/<id>/stream.ts of a Progressive (DLNA) stream, joined
    // from its segments (see dlna/server/ProgressiveStream.hpp); set before
    // the first Listen. Without one, that file answers 404.
    void SetProgressiveHandler(ProgressiveHandler handler);

    // Stops listening and waits for the accept loop to end. No-op when not
    // listening.
    void Close();

    // ip/port are the last Listen's; isRunning is left to the caller
    // (see StreamingSession).
    mango::ServerStatus GetStatus() const;

private:
    void setupRoutes();

    void setupLimits();
    void setupRequestGuard();
    void setupExceptionHandler();
    void setupLogger();
    void setupCorsRoutes();
    void setupStreamRoutes();
    void setupCoverRoute();
    void setupRemoteRoute();
    void setupDlnaRoutes();

    // Binds m_server and starts its accept loop. Called with m_mutex held.
    bool startListeningLocked(const std::string &ip, int port);
    void closeLocked();

    mutable std::mutex m_mutex;
    std::unique_ptr<httplib::Server> m_server;
    std::thread m_listenThread;
    int m_port = 0;
    std::string m_ip;
    std::string m_remoteRoutePattern;
    RemoteHandler m_remoteHandler;
    RemoteHandler m_dlnaHandler;
    ProgressiveHandler m_progressiveHandler;
};
